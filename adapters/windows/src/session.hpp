#pragma once

#include "protocol.hpp"

#include <mutex>
#include <optional>
#include <set>

namespace serum {

class CoreError : public std::runtime_error {
  public:
    enum class Kind {
        ProtocolMismatch, ThreadRejected, Trap, CreateFailed, InvalidEvent,
        BadFrame, SnapshotFailed, InspectFailed, Closed, MissingCustomView,
        MissingCustomEffect, InvalidManifest,
    };

    CoreError(Kind kind, const std::string& message, int32_t trap_code = 0)
        : std::runtime_error(message), kind_(kind), trap_code_(trap_code) {}
    Kind kind() const { return kind_; }
    int32_t trap_code() const { return trap_code_; }

  private:
    Kind kind_;
    int32_t trap_code_ = 0;
};

/// One Blood app instance. All calls are serialized by a mutex (the serial
/// core queue), wrapped in blood_thread_enter/blood_thread_leave, and the trap
/// code is checked after every exported call.
class CoreSession {
  public:
    static Manifest fetch_manifest();

    CoreSession(const HostInfo& host,
                const std::optional<Bytes>& saved_snapshot = std::nullopt,
                const std::optional<std::set<std::string>>& registered_views = std::nullopt,
                const std::optional<std::set<std::string>>& registered_effects = std::nullopt);
    ~CoreSession();

    CoreSession(const CoreSession&) = delete;
    CoreSession& operator=(const CoreSession&) = delete;

    Frame dispatch(const Event& event);
    Bytes snapshot();
    std::string inspect();
    void destroy();
    bool is_open() const;
    const Manifest& manifest() const { return manifest_; }

  private:
    mutable std::mutex mu_;
    uint64_t handle_ = 0;
    bool closed_ = false;
    Manifest manifest_;
};

}  // namespace serum
