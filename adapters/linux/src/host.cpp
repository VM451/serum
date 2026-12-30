#include "host.hpp"

#include <glib/gstdio.h>

#include <algorithm>
#include <fstream>
#include <set>
#include <stdexcept>
#include <utility>
#include <vector>

namespace {

constexpr const char* kPlatform = "linux";

std::string normalize_locale() {
    const char* const* languages = g_get_language_names();
    if (!languages || !languages[0]) return "en-US";
    std::string locale = languages[0];
    const auto dot = locale.find('.');
    if (dot != std::string::npos) locale.resize(dot);
    const auto at = locale.find('@');
    if (at != std::string::npos) locale.resize(at);
    std::replace(locale.begin(), locale.end(), '_', '-');
    if (locale.empty() || locale == "C" || locale == "POSIX") return "en-US";
    return locale;
}

std::string detect_appearance() {
    GtkSettings* settings = gtk_settings_get_default();
    if (!settings) return "light";
    gboolean prefer_dark = FALSE;
    g_object_get(settings, "gtk-application-prefer-dark-theme", &prefer_dark, nullptr);
    return prefer_dark ? "dark" : "light";
}

struct ScheduledEvent {
    LinuxHost* host = nullptr;
    std::weak_ptr<bool> alive;
    serum::Event event;
    bool repaint = true;
};

struct WindowLife {
    LinuxHost* host = nullptr;
    std::weak_ptr<bool> alive;
};

}  // namespace

LinuxHost::LinuxHost(GtkApplication* application) : application_(application) {}

LinuxHost::~LinuxHost() {
    shutdown();
}

void LinuxHost::on_window_destroyed() {
    window_ = nullptr;
    header_ = nullptr;
    body_ = nullptr;
    header_widgets_.clear();
}

void LinuxHost::on_sheet_destroyed() {
    sheet_window_ = nullptr;
    sheet_id_.clear();
}

void LinuxHost::shutdown() {
    if (shut_down_) return;
    shut_down_ = true;
    *alive_ = false;
    close_dialog();
    close_sheet();
    async_effects_.reset();
    if (session_ && session_->is_open()) {
        try {
            persist_snapshot();
        } catch (const std::exception& error) {
            g_warning("snapshot: %s", error.what());
        }
    } else if (pending_snapshot_) {
        try {
            write_file_private("state.srsnap", *pending_snapshot_);
        } catch (const std::exception& error) {
            g_warning("snapshot: %s", error.what());
        }
    }
    const bool prev_suppress = suppress_events_;
    suppress_events_ = true;
    clear_widget_caches();
    suppress_events_ = prev_suppress;
    session_.reset();
}

std::string LinuxHost::data_path(const char* name) const {
    return std::string(g_get_user_data_dir()) + "/serum/" + name;
}

serum::HostInfo LinuxHost::make_host_info() const {
    serum::HostInfo info;
    info.platform = kPlatform;
    info.locale = normalize_locale();
    info.appearance = detect_appearance();
    return info;
}

std::optional<serum::Bytes> LinuxHost::read_snapshot() const {
    std::ifstream input(data_path("state.srsnap"), std::ios::binary);
    if (!input) return std::nullopt;
    input.seekg(0, std::ios::end);
    const auto length = input.tellg();
    if (length < 0 || length > 16 * 1024 * 1024) return std::nullopt;
    input.seekg(0, std::ios::beg);
    serum::Bytes bytes(static_cast<size_t>(length));
    if (length && !input.read(reinterpret_cast<char*>(bytes.data()), length)) return std::nullopt;
    return bytes;
}

void LinuxHost::write_file_private(const char* name, const serum::Bytes& bytes) const {
    const std::string dir = std::string(g_get_user_data_dir()) + "/serum";
    if (g_mkdir_with_parents(dir.c_str(), 0700) != 0) throw std::runtime_error("cannot create Serum data directory");
    GError* error = nullptr;
    if (!g_file_set_contents_full(data_path(name).c_str(), reinterpret_cast<const char*>(bytes.data()),
                                  static_cast<gssize>(bytes.size()), G_FILE_SET_CONTENTS_CONSISTENT,
                                  0600, &error)) {
        std::string message = error && error->message ? error->message : "file write failed";
        g_clear_error(&error);
        throw std::runtime_error(message);
    }
}

void LinuxHost::persist_snapshot() {
    const auto bytes = session_->snapshot();
    pending_snapshot_ = bytes;
    write_file_private("state.srsnap", bytes);
}

void LinuxHost::start_async_effects() {
    std::weak_ptr<bool> weak = alive_;
    async_effects_ = std::make_unique<AsyncEffects>([this, weak](const serum::Event& event) {
        if (auto alive = weak.lock(); alive && *alive) schedule(event);
    });
}

void LinuxHost::start() {
    window_ = GTK_WINDOW(gtk_application_window_new(application_));
    auto* life = new WindowLife{this, alive_};
    g_signal_connect_data(
        window_, "destroy",
        G_CALLBACK(+[](GtkWidget*, gpointer data) {
            auto* life = static_cast<WindowLife*>(data);
            if (auto alive = life->alive.lock(); alive && *alive) life->host->on_window_destroyed();
        }),
        life, +[](gpointer data, GClosure*) { delete static_cast<WindowLife*>(data); }, GConnectFlags(0));
    gtk_window_set_title(window_, "Serum Reference");
    gtk_window_set_default_size(window_, 900, 700);
    header_ = gtk_header_bar_new();
    gtk_window_set_titlebar(window_, header_);
    body_ = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_window_set_child(window_, body_);
    gtk_window_present(window_);

    try {
        const std::set<std::string> views{"reference.status"};
        const std::set<std::string> effects{"reference.attention"};
        const serum::Manifest manifest = serum::CoreSession::fetch_manifest();
        if (manifest.protocol_version != serum::proto::kVersion) {
            throw std::runtime_error("Serum protocol mismatch: host expects " +
                                     std::to_string(serum::proto::kVersion) + ", core reports " +
                                     std::to_string(manifest.protocol_version));
        }
        for (const auto& view : manifest.custom_views) {
            if (!views.count(view)) {
                throw std::runtime_error("Missing custom view '" + view + "' for platform " + kPlatform);
            }
        }
        for (const auto& effect : manifest.custom_effects) {
            if (!effects.count(effect)) {
                throw std::runtime_error("Missing custom effect '" + effect + "' for platform " + kPlatform);
            }
        }
        const auto saved = read_snapshot();
        recovery_ = serum::RecoveryPolicy(saved);
        pending_snapshot_ = saved;
        start_async_effects();
        session_ = std::make_unique<serum::CoreSession>(make_host_info(), saved);
        dispatch(serum::Event::lifecycle("start"));
    } catch (const std::exception& error) {
        show_error(error.what());
    }
}

void LinuxHost::schedule(serum::Event event, bool repaint) {
    if (!*alive_) return;
    auto* pending = new ScheduledEvent{this, alive_, std::move(event), repaint};
    g_idle_add_full(
        G_PRIORITY_DEFAULT_IDLE,
        +[](gpointer data) -> gboolean {
            auto* pending = static_cast<ScheduledEvent*>(data);
            if (auto alive = pending->alive.lock(); alive && *alive) {
                pending->host->dispatch(pending->event, pending->repaint);
            }
            return G_SOURCE_REMOVE;
        },
        pending, +[](gpointer data) { delete static_cast<ScheduledEvent*>(data); });
}

void LinuxHost::show_error(const std::string& message) {
    g_warning("Serum Linux: %s", message.c_str());
    if (!window_ || !*alive_) return;
    GtkAlertDialog* alert = gtk_alert_dialog_new("%s", message.c_str());
    gtk_alert_dialog_show(alert, window_);
    g_object_unref(alert);
}

void LinuxHost::dispatch(const serum::Event& event, bool repaint) {
    if (!*alive_ || !session_ || !session_->is_open()) return;
    if (dispatching_) {
        pending_events_.push_back(QueuedEvent{event, repaint});
        return;
    }
    dispatching_ = true;
    pending_events_.push_back(QueuedEvent{event, repaint});
    while (!pending_events_.empty() && *alive_ && session_ && session_->is_open()) {
        QueuedEvent current = std::move(pending_events_.front());
        pending_events_.pop_front();
        try {
            auto next = session_->dispatch(current.event);
            if (reconciler_.apply(next).stale) continue;
            const auto effects = next.effects;
            frame_ = std::move(next);
            sync_fields(frame_->root);
            if (async_effects_) async_effects_->cancel_inactive(frame_->root);
            if (current.repaint) render();
            try {
                const serum::Bytes snapshot = session_->snapshot();
                pending_snapshot_ = snapshot;
                recovery_.note_healthy(snapshot);
            } catch (const std::exception& error) {
                g_warning("snapshot after dispatch failed: %s", error.what());
            }
            for (const auto& effect : effects) execute_effect(effect);
        } catch (const serum::CoreError& error) {
            if (error.kind() == serum::CoreError::Kind::Trap) {
                pending_events_.clear();
                dispatching_ = false;
                g_warning("Serum Linux core trap: %s", error.what());
                recover_from_trap();
                return;
            }
            if (error.kind() == serum::CoreError::Kind::InvalidEvent) {
                g_warning("Serum Linux rejected event for '%s': %s", current.event.node.c_str(), error.what());
            } else {
                show_error(error.what());
            }
        } catch (const std::exception& error) {
            show_error(error.what());
        }
    }
    dispatching_ = false;
}

void LinuxHost::sync_fields(const serum::Node& root) {
    std::set<std::string> seen;
    auto walk = [&](auto& self, const serum::Node& node) -> void {
        if (node.kind == serum::NodeKind::TextField || node.kind == serum::NodeKind::SecureField) {
            const uint64_t revision = node.props.u64("revision").value_or(0);
            const std::string text = node.kind == serum::NodeKind::SecureField
                                         ? ""
                                         : node.props.str("text").value_or("");
            seen.insert(node.id);
            auto it = fields_.find(node.id);
            if (it == fields_.end()) {
                fields_.emplace(node.id, serum::FieldSyncModel(text, revision));
            } else {
                it->second.apply_core_text(text, revision);
            }
        }
        for (const auto& child : node.children) self(self, child);
    };
    walk(walk, root);
    for (auto it = fields_.begin(); it != fields_.end();) {
        if (!seen.count(it->first)) it = fields_.erase(it);
        else ++it;
    }
}

void LinuxHost::recover_from_trap() {
    close_dialog();
    close_sheet();
    async_effects_.reset();
    session_.reset();
    frame_.reset();
    reconciler_.reset();
    pending_snapshot_.reset();
    sync_completed_.clear();
    fields_.clear();
    const bool prev_suppress = suppress_events_;
    suppress_events_ = true;
    clear_widget_caches();
    suppress_events_ = prev_suppress;

    serum::RecoveryPlan plan = recovery_.note_trap();
    for (int attempt = 1; attempt <= 4; ++attempt) {
        if (plan.action == serum::RecoveryPlan::Action::Restore) {
            show_error("Serum core trapped. The instance was discarded and the last saved state was restored.");
        } else {
            if (plan.snapshot) {
                try {
                    write_file_private("state.bad.snap", *plan.snapshot);
                } catch (const std::exception& error) {
                    g_warning("failed to save state.bad.snap: %s", error.what());
                }
            }
            show_error("Serum core trapped again while restoring. The app started clean and saved state.bad.snap.");
        }
        std::string error;
        bool trapped = false;
        if (try_restart(plan.snapshot, error, trapped)) return;
        g_warning("Recovery attempt %d failed: %s", attempt, error.c_str());
        if (trapped) {
            plan = recovery_.note_trap();
        } else if (plan.action == serum::RecoveryPlan::Action::Restore) {
            plan = recovery_.note_restore_failed();
        } else {
            show_error("Serum could not restart: " + error);
            return;
        }
    }
    show_error("Serum core kept trapping during recovery. The bad snapshot was saved as state.bad.snap.");
}

bool LinuxHost::try_restart(const std::optional<serum::Bytes>& snapshot, std::string& error, bool& trapped) {
    trapped = false;
    async_effects_.reset();
    session_.reset();
    try {
        start_async_effects();
        auto session = std::make_unique<serum::CoreSession>(make_host_info(), snapshot);
        serum::Frame frame = session->dispatch(serum::Event::lifecycle("resume"));
        session_ = std::move(session);
        if (!reconciler_.apply(frame).stale) {
            const auto effects = frame.effects;
            frame_ = std::move(frame);
            sync_fields(frame_->root);
            if (async_effects_) async_effects_->cancel_inactive(frame_->root);
            render();
            try {
                const serum::Bytes fresh = session_->snapshot();
                pending_snapshot_ = fresh;
                recovery_.note_healthy(fresh);
            } catch (const std::exception& snap_error) {
                g_warning("snapshot after recovery failed: %s", snap_error.what());
            }
            for (const auto& effect : effects) execute_effect(effect);
        }
        return true;
    } catch (const serum::CoreError& err) {
        trapped = err.kind() == serum::CoreError::Kind::Trap;
        error = err.what();
        async_effects_.reset();
        session_.reset();
        return false;
    } catch (const std::exception& err) {
        error = err.what();
        async_effects_.reset();
        session_.reset();
        return false;
    }
}

void LinuxHost::execute_storage_effect(const serum::Effect& effect, serum::Props& result, std::string& status) {
    const std::string key = effect.payload.str("key").value_or("");
    GKeyFile* file = g_key_file_new();
    GError* error = nullptr;
    const std::string path = data_path("storage.ini");
    const std::string directory = std::string(g_get_user_data_dir()) + "/serum";
    const bool loaded = g_key_file_load_from_file(file, path.c_str(), G_KEY_FILE_NONE, &error);
    if (!loaded && g_error_matches(error, G_FILE_ERROR, G_FILE_ERROR_NOENT)) g_clear_error(&error);
    if (key.empty() && !error) {
        g_set_error_literal(&error, G_KEY_FILE_ERROR, G_KEY_FILE_ERROR_INVALID_VALUE, "Missing storage key");
    }
    if (!error && effect.kind == serum::proto::kEffectStorageGet) {
        char* value = g_key_file_get_string(file, "values", key.c_str(), &error);
        if (!error && value) {
            result.set_str("value", value);
            status = "success";
        }
        g_free(value);
    } else if (!error) {
        if (effect.kind == serum::proto::kEffectStorageSet) {
            const auto value = effect.payload.str("value");
            if (value) g_key_file_set_string(file, "values", key.c_str(), value->c_str());
            else g_set_error_literal(&error, G_KEY_FILE_ERROR, G_KEY_FILE_ERROR_INVALID_VALUE, "Missing storage value");
        } else {
            g_key_file_remove_key(file, "values", key.c_str(), nullptr);
        }
        if (!error && g_mkdir_with_parents(directory.c_str(), 0700) != 0) {
            g_set_error_literal(&error, G_FILE_ERROR, G_FILE_ERROR_FAILED, "Cannot create storage directory");
        }
        if (!error) {
            gsize length = 0;
            char* contents = g_key_file_to_data(file, &length, &error);
            if (!error && g_file_set_contents_full(path.c_str(), contents, static_cast<gssize>(length),
                                                   G_FILE_SET_CONTENTS_CONSISTENT, 0600, &error)) {
                status = "success";
            }
            g_free(contents);
        }
    }
    if (error && error->message) result.set_str("message", error->message);
    g_clear_error(&error);
    g_key_file_unref(file);
}

void LinuxHost::execute_effect(const serum::Effect& effect) {
    if (async_effects_ && async_effects_->submit(effect)) return;
    if (!sync_completed_.insert(effect.request_id).second) return;
    serum::Props result;
    std::string status = "failure";
    if (effect.kind == "reference.attention") {
        if (window_) gtk_widget_error_bell(GTK_WIDGET(window_));
        status = "success";
    } else if (effect.kind == serum::proto::kEffectStorageGet ||
               effect.kind == serum::proto::kEffectStorageSet ||
               effect.kind == serum::proto::kEffectStorageRemove) {
        execute_storage_effect(effect, result, status);
    } else {
        g_warning("Unsupported effect '%s' for platform %s", effect.kind.c_str(), kPlatform);
        result.set_str("message", "Unsupported effect '" + effect.kind + "' for platform " + kPlatform + ".");
    }
    schedule(serum::Event::effect_result(effect.request_id, status, result));
}
