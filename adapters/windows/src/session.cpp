#include "session.hpp"
#include "codec.hpp"

#include "serum/serum.h"

#include <cstring>
#include <vector>

namespace serum {
namespace {

constexpr uint64_t kMaxBufferBytes = 64ull * 1024ull * 1024ull;

struct ThreadGuard {
    bool entered = false;
    ThreadGuard() { entered = blood_thread_enter() == 0; }
    ~ThreadGuard() {
        if (entered) blood_thread_leave();
    }
    ThreadGuard(const ThreadGuard&) = delete;
    ThreadGuard& operator=(const ThreadGuard&) = delete;
};

void check_trap(const char* during) {
    int32_t code = blood_last_trap_code();
    if (code != 0) {
        const char* msg = blood_last_trap_msg();
        std::string text = msg ? std::string(msg) : std::string("no trap message");
        throw CoreError(CoreError::Kind::Trap,
                        std::string("Serum core trap during ") + during + ": code " + std::to_string(code) + ": " + text,
                        code);
    }
}

Bytes take_buffer(uint8_t* ptr, uint64_t len) {
    if (!ptr) return {};
    Bytes out;
    if (len > 0) {
        if (len > kMaxBufferBytes) {
            serum_release(ptr);
            throw CoreError(CoreError::Kind::BadFrame, "Serum core returned an oversized buffer.");
        }
        out.assign(ptr, ptr + len);
    }
    serum_release(ptr);
    check_trap("serum_release");
    return out;
}

std::string protocol_mismatch_message(uint32_t got) {
    return "Serum protocol mismatch: host expects " + std::to_string(proto::kVersion) + ", core library reports " +
           std::to_string(got) + ". Update the core library and the adapter together.";
}

}  // namespace

Manifest CoreSession::fetch_manifest() {
    ThreadGuard guard;
    if (!guard.entered) throw CoreError(CoreError::Kind::ThreadRejected, "Blood runtime rejected the foreign thread.");
    uint64_t out_len = 0;
    uint8_t* ptr = serum_app_manifest(&out_len);
    check_trap("serum_app_manifest");
    if (!ptr) throw CoreError(CoreError::Kind::InvalidManifest, "Invalid Serum app manifest: serum_app_manifest returned NULL");
    Bytes bytes = take_buffer(ptr, out_len);
    Props props;
    try {
        props = decode_props(bytes);
    } catch (const DecodeError& e) {
        throw CoreError(CoreError::Kind::InvalidManifest, std::string("Invalid Serum app manifest: ") + e.what());
    }
    Manifest m;
    auto name = props.str("name");
    auto proto_v = props.u64("protocol");
    auto snap = props.u64("snapshot_version");
    if (!name) throw CoreError(CoreError::Kind::InvalidManifest, "Invalid Serum app manifest: missing name");
    if (!proto_v) throw CoreError(CoreError::Kind::InvalidManifest, "Invalid Serum app manifest: missing protocol");
    if (!snap || *snap < 1 || *snap > 65535) throw CoreError(CoreError::Kind::InvalidManifest, "Invalid Serum app manifest: bad snapshot_version");
    m.name = *name;
    m.protocol_version = *proto_v;
    m.snapshot_version = *snap;
    m.custom_views = props.strs("custom_views").value_or(std::vector<std::string>{});
    m.custom_effects = props.strs("custom_effects").value_or(std::vector<std::string>{});
    m.builtin_effects = props.strs("builtin_effects").value_or(std::vector<std::string>{});
    return m;
}

CoreSession::CoreSession(const HostInfo& host,
                         const std::optional<Bytes>& saved_snapshot,
                         const std::optional<std::set<std::string>>& registered_views,
                         const std::optional<std::set<std::string>>& registered_effects)
    : manifest_(fetch_manifest()) {
    if (manifest_.protocol_version != proto::kVersion) {
        throw CoreError(CoreError::Kind::ProtocolMismatch, protocol_mismatch_message(static_cast<uint32_t>(manifest_.protocol_version)));
    }
    if (registered_views) {
        for (const auto& view : manifest_.custom_views) {
            if (!registered_views->count(view)) {
                throw CoreError(CoreError::Kind::MissingCustomView,
                                "Missing custom view registration '" + view + "' for platform windows. Refusing to start.");
            }
        }
    }
    if (registered_effects) {
        for (const auto& effect : manifest_.custom_effects) {
            if (!registered_effects->count(effect)) {
                throw CoreError(CoreError::Kind::MissingCustomEffect,
                                "Missing custom effect handler '" + effect + "' for platform windows. Refusing to start.");
            }
        }
    }

    std::lock_guard<std::mutex> lock(mu_);
    ThreadGuard guard;
    if (!guard.entered) throw CoreError(CoreError::Kind::ThreadRejected, "Blood runtime rejected the foreign thread.");
    uint32_t reported = serum_protocol_version();
    check_trap("serum_protocol_version");
    if (reported != proto::kVersion) {
        throw CoreError(CoreError::Kind::ProtocolMismatch, protocol_mismatch_message(reported));
    }
    Bytes host_bytes = encode_host_info(host);
    Bytes saved = saved_snapshot.value_or(Bytes{});
    uint64_t handle = serum_create(host_bytes.empty() ? nullptr : host_bytes.data(), host_bytes.size(),
                                   saved.empty() ? nullptr : saved.data(), saved.size());
    check_trap("serum_create");
    if (handle == 0) {
        throw CoreError(CoreError::Kind::CreateFailed,
                        "Serum core refused to create an app instance (invalid host info or out of memory).");
    }
    handle_ = handle;
}

CoreSession::~CoreSession() {
    try {
        destroy();
    } catch (...) {
    }
}

Frame CoreSession::dispatch(const Event& event) {
    std::lock_guard<std::mutex> lock(mu_);
    if (closed_ || handle_ == 0) throw CoreError(CoreError::Kind::Closed, "Serum core instance is closed.");
    ThreadGuard guard;
    if (!guard.entered) throw CoreError(CoreError::Kind::ThreadRejected, "Blood runtime rejected the foreign thread.");
    Bytes bytes = encode_event(event);
    uint64_t out_len = 0;
    uint8_t* ptr = serum_dispatch(handle_, bytes.empty() ? nullptr : bytes.data(), bytes.size(), &out_len);
    check_trap("serum_dispatch");
    if (!ptr) throw CoreError(CoreError::Kind::InvalidEvent, "Serum core rejected the event (null frame, no trap).");
    Bytes frame_bytes = take_buffer(ptr, out_len);
    try {
        return decode_frame(frame_bytes);
    } catch (const DecodeError& e) {
        throw CoreError(CoreError::Kind::BadFrame, std::string("Serum core returned an invalid frame: ") + e.what());
    }
}

Bytes CoreSession::snapshot() {
    std::lock_guard<std::mutex> lock(mu_);
    if (closed_ || handle_ == 0) throw CoreError(CoreError::Kind::Closed, "Serum core instance is closed.");
    ThreadGuard guard;
    if (!guard.entered) throw CoreError(CoreError::Kind::ThreadRejected, "Blood runtime rejected the foreign thread.");
    uint64_t out_len = 0;
    uint8_t* ptr = serum_snapshot(handle_, &out_len);
    check_trap("serum_snapshot");
    if (!ptr) throw CoreError(CoreError::Kind::SnapshotFailed, "Serum core could not produce a snapshot.");
    return take_buffer(ptr, out_len);
}

std::string CoreSession::inspect() {
    std::lock_guard<std::mutex> lock(mu_);
    if (closed_ || handle_ == 0) throw CoreError(CoreError::Kind::Closed, "Serum core instance is closed.");
    ThreadGuard guard;
    if (!guard.entered) throw CoreError(CoreError::Kind::ThreadRejected, "Blood runtime rejected the foreign thread.");
    uint64_t out_len = 0;
    uint8_t* ptr = serum_inspect(handle_, &out_len);
    check_trap("serum_inspect");
    if (!ptr) throw CoreError(CoreError::Kind::InspectFailed, "Serum core could not produce the JSON tree dump.");
    Bytes bytes = take_buffer(ptr, out_len);
    return std::string(bytes.begin(), bytes.end());
}

void CoreSession::destroy() {
    std::lock_guard<std::mutex> lock(mu_);
    if (closed_ || handle_ == 0) return;
    uint64_t handle = handle_;
    handle_ = 0;
    closed_ = true;
    ThreadGuard guard;
    if (!guard.entered) return;
    serum_destroy(handle);
    // A destroy trap is logged by the caller; nothing can be done about it here.
    (void)blood_last_trap_code();
    check_trap("serum_destroy");
}

bool CoreSession::is_open() const {
    std::lock_guard<std::mutex> lock(mu_);
    return !closed_ && handle_ != 0;
}

}  // namespace serum
