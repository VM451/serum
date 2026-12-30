#include "pch.h"
#include "ReferenceHost.h"

#include "reconciler.hpp"
#include "PlatformEffects.h"

#include <chrono>

namespace serumwin {
namespace {
long long now_ms() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

std::filesystem::path utf8_path(const std::string& utf8) {
    return std::filesystem::u8path(utf8);
}
}  // namespace

ReferenceHost::ReferenceHost(Callbacks callbacks, std::string storage_dir, uint64_t watchdog_ms)
    : callbacks_(std::move(callbacks)), storage_dir_(utf8_path(storage_dir)), watchdog_ms_(watchdog_ms) {}

ReferenceHost::~ReferenceHost() {
    watch_stop_.store(true);
    if (watchdog_thread_.joinable()) watchdog_thread_.join();
    if (effects_) effects_.reset();  // cancels active effects, joins timer thread
    if (session_) {
        session_->destroy();
        session_.reset();
    }
}

void ReferenceHost::set_poster(std::function<void(std::function<void()>)> poster) { poster_ = std::move(poster); }

void ReferenceHost::post(std::function<void()> fn) {
    if (poster_) {
        poster_(std::move(fn));
    } else {
        fn();
    }
}

void ReferenceHost::diagnostic(const std::string& message) {
    if (callbacks_.on_diagnostic) callbacks_.on_diagnostic(message);
}

void ReferenceHost::notify(const std::string& message) {
    if (callbacks_.on_notification) callbacks_.on_notification(message);
}

// ---------------------------------------------------------------------------
// Startup and lifecycle

bool ReferenceHost::start() {
    if (started_) return session_ != nullptr;
    started_ = true;

    auto weak = weak_from_this();
    auto self = weak.lock();
    registry_ = serumwin::make_platform_registry([weak](std::function<void()> fn) {
        if (auto host = weak.lock()) host->post(std::move(fn));
    });
    effects_ = std::make_unique<serum::EffectExecutor>(
        registry_,
        [weak](const serum::Event& event) {
            if (auto host = weak.lock()) {
                host->post([weak, event]() {
                    if (auto h = weak.lock()) h->dispatch(event);
                });
            }
        },
        [weak](const std::string& message) {
            if (auto host = weak.lock()) {
                host->post([weak, message]() {
                    if (auto h = weak.lock()) h->diagnostic(message);
                });
            }
        });

    watch_stop_.store(false);
    watchdog_thread_ = std::thread([this]() { watchdog_loop(); });

    auto stop_watchdog = [this]() {
        watch_stop_.store(true);
        if (watchdog_thread_.joinable()) watchdog_thread_.join();
    };

    try {
        serum::Manifest manifest = serum::CoreSession::fetch_manifest();
        for (const auto& view : manifest.custom_views) {
            if (!views_.count(view)) {
                startup_error_ = "Missing custom view '" + view + "' for platform windows";
                stop_watchdog();
                return false;
            }
        }
        for (const auto& effect : manifest.custom_effects) {
            if (!registry_->contains(effect)) {
                startup_error_ = "Missing custom effect '" + effect + "' for platform windows";
                stop_watchdog();
                return false;
            }
        }
        serum::HostInfo host;
        host.platform = "windows";
        host.locale = host_locale_;
        host.appearance = host_appearance_;
        std::optional<serum::Bytes> saved = load_snapshot();
        session_ = std::make_unique<serum::CoreSession>(host, saved, views_, registry_->kinds());
        apply_frame(session_->dispatch(serum::Event::lifecycle("start")));
        return true;
    } catch (const std::exception& e) {
        startup_error_ = e.what();
        if (session_) {
            session_->destroy();
            session_.reset();
        }
        stop_watchdog();
        return false;
    }
}

void ReferenceHost::shutdown() {
    persist_now();
    watch_stop_.store(true);
    if (watchdog_thread_.joinable()) watchdog_thread_.join();
    if (effects_) effects_->cancel_all();
    if (session_) {
        session_->destroy();
        session_.reset();
    }
}

// ---------------------------------------------------------------------------
// Event entry points

void ReferenceHost::press(const std::string& node_id) { dispatch(serum::Event::press(node_id)); }
void ReferenceHost::submit_form(const std::string& node_id) { dispatch(serum::Event::submit(node_id)); }
void ReferenceHost::focus(const std::string& node_id) { dispatch(serum::Event::focus(node_id)); }
void ReferenceHost::dismiss(const std::string& node_id) { dispatch(serum::Event::dismiss(node_id)); }
void ReferenceHost::select(const std::string& node_id, const std::string& key) { dispatch(serum::Event::select(node_id, key)); }
void ReferenceHost::list_range(const std::string& node_id, uint64_t first, uint64_t visible) {
    dispatch(serum::Event::range(node_id, first, visible));
}
void ReferenceHost::dialog_action(const std::string& node_id, const std::string& key) {
    dispatch(serum::Event::action(node_id, key));
}

void ReferenceHost::toggle(const std::string& node_id, bool checked) {
    serum::Props payload;
    payload.set_bool("checked", checked);
    dispatch(serum::Event::change(node_id, payload));
}

void ReferenceHost::system_appearance(const std::string& appearance) {
    host_appearance_ = appearance;
    if (!session_) return;
    serum::Event event = serum::Event::lifecycle("appearance");
    event.payload.set_str("appearance", appearance);
    dispatch(event);
}

void ReferenceHost::system_locale(const std::string& locale) {
    host_locale_ = locale;
    if (!session_) return;
    serum::Event event = serum::Event::lifecycle("locale");
    event.payload.set_str("locale", locale);
    dispatch(event);
}

void ReferenceHost::text_changed(const std::string& node_id, const std::string& text) {
    if (!session_) return;
    serum::FieldSyncModel& model = fields_[node_id];
    auto change = model.local_edit(text);
    if (!change) return;
    serum::Props payload;
    payload.set_u64("revision", change->revision);
    payload.set_str("text", change->text);
    dispatch(serum::Event::change(node_id, payload));
}

void ReferenceHost::composition_started(const std::string& node_id) { fields_[node_id].begin_composition(); }

std::optional<std::string> ReferenceHost::composition_ended(const std::string& node_id, const std::string& text) {
    serum::FieldSyncModel& model = fields_[node_id];
    serum::CompositionEnd end = model.end_composition(text);
    if (end.has_change) {
        serum::Props payload;
        payload.set_u64("revision", end.change.revision);
        payload.set_str("text", end.change.text);
        dispatch(serum::Event::change(node_id, payload));
        return std::nullopt;
    }
    if (end.has_adopt) return end.adopt_text;
    return std::nullopt;
}

serum::FieldSyncModel& ReferenceHost::field_model(const std::string& node_id) { return fields_[node_id]; }

// ---------------------------------------------------------------------------
// Dispatch and frame application

void ReferenceHost::dispatch(serum::Event event) {
    if (!session_ || !session_->is_open()) return;
    watch_begin(event);
    std::optional<serum::Frame> next;
    try {
        next = session_->dispatch(event);
    } catch (const serum::CoreError& e) {
        watch_end();
        if (e.kind() == serum::CoreError::Kind::Trap) {
            recover_from_trap();
        } else if (e.kind() == serum::CoreError::Kind::InvalidEvent) {
            diagnostic("Core rejected event for node '" + event.node + "': " + e.what());
        } else {
            diagnostic(std::string("Core error during dispatch: ") + e.what());
            notify(e.what());
        }
        return;
    } catch (const std::exception& e) {
        watch_end();
        diagnostic(std::string("Core error during dispatch: ") + e.what());
        notify(e.what());
        return;
    }
    watch_end();
    apply_frame(std::move(*next));
}

void ReferenceHost::apply_frame(serum::Frame frame) {
    has_frame_ = true;
    frame_ = std::move(frame);
    sync_fields(frame_.root);

    // Scopes that stay alive: "app" always, "screen.X" while node screen.X exists.
    std::set<std::string> alive{"app"};
    std::function<void(const serum::Node&)> walk = [&](const serum::Node& node) {
        if (node.id.rfind("screen.", 0) == 0) alive.insert(node.id);
        for (const auto& child : node.children) walk(child);
    };
    walk(frame_.root);
    if (effects_) effects_->cancel_scopes(alive);

    if (callbacks_.on_frame) callbacks_.on_frame(frame_);

    if (session_ && session_->is_open()) {
        try {
            serum::Bytes snapshot = session_->snapshot();
            pending_persist_ = snapshot;
            recovery_.note_healthy(snapshot);
        } catch (const std::exception& e) {
            diagnostic(std::string("Snapshot after dispatch failed: ") + e.what());
        }
    }
    if (effects_) {
        for (const auto& effect : frame_.effects) effects_->submit(effect);
    }
}

void ReferenceHost::sync_fields(const serum::Node& root) {
    std::set<std::string> seen;
    std::function<void(const serum::Node&)> walk = [&](const serum::Node& node) {
        if (node.kind == serum::NodeKind::TextField) {
            const std::string text = node.props.str("text").value_or("");
            const uint64_t revision = node.props.u64("revision").value_or(0);
            seen.insert(node.id);
            auto it = fields_.find(node.id);
            if (it == fields_.end()) {
                fields_.emplace(node.id, serum::FieldSyncModel(text, revision));
            } else {
                it->second.apply_core_text(text, revision);
            }
        } else if (node.kind == serum::NodeKind::SecureField) {
            const uint64_t revision = node.props.u64("revision").value_or(0);
            seen.insert(node.id);
            auto it = fields_.find(node.id);
            if (it == fields_.end()) {
                fields_.emplace(node.id, serum::FieldSyncModel("", revision));
            } else {
                it->second.apply_core_text("", revision);
            }
        }
        for (const auto& child : node.children) walk(child);
    };
    walk(root);
    for (auto it = fields_.begin(); it != fields_.end();) {
        if (!seen.count(it->first)) {
            it = fields_.erase(it);
        } else {
            ++it;
        }
    }
}

// ---------------------------------------------------------------------------
// Trap recovery (same retry policy as the macOS host)

void ReferenceHost::recover_from_trap() {
    if (session_) {
        session_->destroy();
        session_.reset();
    }
    if (effects_) effects_->cancel_all();
    pending_persist_.reset();
    has_frame_ = false;

    serum::RecoveryPlan plan = recovery_.note_trap();
    for (int attempt = 1; attempt <= 4; ++attempt) {
        if (plan.action == serum::RecoveryPlan::Action::Restore) {
            notify("Serum core trapped. The instance was discarded and the last saved state was restored.");
        } else {
            if (plan.bad_snapshot()) save_bad_snapshot(*plan.bad_snapshot());
            notify("Serum core trapped again while restoring. The app started clean and kept the bad snapshot for diagnosis.");
        }
        std::string error;
        bool trapped = false;
        if (try_restart(plan.snapshot, error, trapped)) return;
        diagnostic("Recovery attempt " + std::to_string(attempt) + " failed: " + error);
        if (trapped) {
            plan = recovery_.note_trap();
        } else if (plan.action == serum::RecoveryPlan::Action::Restore) {
            plan = recovery_.note_restore_failed();
        } else {
            startup_error_ = "Serum could not restart: " + error;
            notify(startup_error_);
            return;
        }
    }
    notify("Serum core kept trapping during recovery. The bad snapshot was kept for diagnosis.");
}

bool ReferenceHost::try_restart(const std::optional<serum::Bytes>& snapshot, std::string& error, bool& trapped) {
    trapped = false;
    if (session_) {
        session_->destroy();
        session_.reset();
    }
    if (effects_) effects_->cancel_all();
    try {
        serum::HostInfo host;
        host.platform = "windows";
        host.locale = host_locale_;
        host.appearance = host_appearance_;
        auto session = std::make_unique<serum::CoreSession>(host, snapshot, views_, registry_->kinds());
        serum::Frame frame;
        try {
            frame = session->dispatch(serum::Event::lifecycle("resume"));
        } catch (...) {
            session->destroy();
            throw;
        }
        session_ = std::move(session);
        apply_frame(std::move(frame));
        return true;
    } catch (const serum::CoreError& e) {
        trapped = e.kind() == serum::CoreError::Kind::Trap;
        error = e.what();
        return false;
    } catch (const std::exception& e) {
        error = e.what();
        return false;
    }
}

// ---------------------------------------------------------------------------
// Snapshot storage (LocalFolder\state.srsnap and state.bad.srsnap)

std::optional<serum::Bytes> ReferenceHost::load_snapshot() const {
    std::ifstream in(storage_dir_ / "state.srsnap", std::ios::binary);
    if (!in) return std::nullopt;
    std::string data((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (data.empty()) return std::nullopt;
    return serum::Bytes(data.begin(), data.end());
}

void ReferenceHost::save_snapshot(const serum::Bytes& bytes) const {
    try {
        std::filesystem::create_directories(storage_dir_);
        std::filesystem::path tmp = storage_dir_ / "state.srsnap.tmp";
        {
            std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
            if (!out) return;
            out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        }
        std::filesystem::rename(tmp, storage_dir_ / "state.srsnap");
    } catch (const std::exception&) {
        // Best effort: the next healthy frame retries the persist.
    }
}

void ReferenceHost::save_bad_snapshot(const serum::Bytes& bytes) const {
    try {
        std::filesystem::create_directories(storage_dir_);
        std::ofstream out(storage_dir_ / "state.bad.srsnap", std::ios::binary | std::ios::trunc);
        if (!out) return;
        out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    } catch (const std::exception&) {
    }
}

void ReferenceHost::persist_now() {
    if (pending_persist_) {
        save_snapshot(*pending_persist_);
        pending_persist_.reset();
    } else if (recovery_.last_good_snapshot()) {
        save_snapshot(*recovery_.last_good_snapshot());
    }
}

std::string ReferenceHost::inspect_json() {
    if (!session_ || !session_->is_open()) return "{}";
    try {
        return session_->inspect();
    } catch (const std::exception& e) {
        diagnostic(std::string("serum_inspect failed: ") + e.what());
        return "{}";
    }
}

// ---------------------------------------------------------------------------
// Watchdog: reports a dispatch that exceeds the budget; never kills the core.

void ReferenceHost::watch_begin(const serum::Event& event) {
    {
        std::lock_guard<std::mutex> lock(watch_mu_);
        watch_node_ = event.node;
    }
    watch_flag_.store(false);
    watch_started_ms_.store(now_ms());
    watch_active_.store(true);
}

void ReferenceHost::watch_end() {
    watch_active_.store(false);
    if (watch_flag_.exchange(false) && callbacks_.on_busy) callbacks_.on_busy(false);
}

void ReferenceHost::watchdog_loop() {
    while (!watch_stop_.load()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        if (!watch_active_.load() || watch_flag_.load()) continue;
        long long elapsed = now_ms() - watch_started_ms_.load();
        if (elapsed < static_cast<long long>(watchdog_ms_)) continue;
        if (watch_flag_.exchange(true)) continue;
        std::string node;
        {
            std::lock_guard<std::mutex> lock(watch_mu_);
            node = watch_node_;
        }
        auto weak = weak_from_this();
        if (auto self = weak.lock()) {
            uint64_t budget = watchdog_ms_;
            self->post([weak, node, budget]() {
                auto host = weak.lock();
                if (!host || !host->watch_flag_.load()) return;
                host->diagnostic("Watchdog: serum_dispatch exceeded " + std::to_string(budget) + " ms for node '" + node +
                                 "'; showing busy state. The host does not kill the core thread.");
                if (host->callbacks_.on_busy) host->callbacks_.on_busy(true);
            });
        }
    }
}

}  // namespace serumwin
