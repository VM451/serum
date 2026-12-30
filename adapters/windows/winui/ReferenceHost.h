#pragma once

#include "codec.hpp"
#include "effects.hpp"
#include "field_sync.hpp"
#include "recovery.hpp"
#include "session.hpp"

#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>

namespace serumwin {

/// Host-side controller for the Windows reference app: owns the Blood core
/// session, the effect executor, the field sync models and the snapshot store.
/// UI framework types stay in MainWindow; this class is plain C++17 so it can
/// be reviewed and reasoned about without WinRT.
///
/// Threading: every public method must run on the UI thread. Effect results
/// arrive on worker threads and are posted back through `poster`.
class ReferenceHost : public std::enable_shared_from_this<ReferenceHost> {
  public:
    struct Callbacks {
        std::function<void(const serum::Frame&)> on_frame;
        std::function<void(const std::string&)> on_diagnostic;
        std::function<void(const std::string&)> on_notification;
        std::function<void(bool)> on_busy;
    };

    ReferenceHost(Callbacks callbacks, std::string storage_dir, uint64_t watchdog_ms = 2000);
    ~ReferenceHost();

    /// Installs the UI-thread poster (DispatcherQueue.TryEnqueue wrapper).
    void set_poster(std::function<void(std::function<void()>)> poster);

    /// Validates the manifest, loads the saved snapshot and dispatches
    /// lifecycle("start"). On failure returns false and sets startup_error(),
    /// which names the platform ("windows") for missing custom views/effects.
    bool start();
    bool running() const { return session_ != nullptr; }
    const std::string& startup_error() const { return startup_error_; }
    const serum::Frame& frame() const { return frame_; }
    bool has_frame() const { return has_frame_; }

    // Event entry points (all run on the UI thread).
    void press(const std::string& node_id);
    void submit_form(const std::string& node_id);
    void toggle(const std::string& node_id, bool checked);
    void select(const std::string& node_id, const std::string& key);
    void list_range(const std::string& node_id, uint64_t first, uint64_t visible);
    void dialog_action(const std::string& node_id, const std::string& key);
    void dismiss(const std::string& node_id);
    void focus(const std::string& node_id);
    void system_appearance(const std::string& appearance);
    void system_locale(const std::string& locale);
    void text_changed(const std::string& node_id, const std::string& text);
    void composition_started(const std::string& node_id);
    /// Returns the text the UI should adopt when a deferred core update is
    /// applied at composition end (empty optional when nothing to adopt).
    std::optional<std::string> composition_ended(const std::string& node_id, const std::string& text);

    serum::FieldSyncModel& field_model(const std::string& node_id);
    std::string inspect_json();
    void persist_now();
    void shutdown();

  private:
    void dispatch(serum::Event event);
    void apply_frame(serum::Frame frame);
    void sync_fields(const serum::Node& node);
    void recover_from_trap();
    bool try_restart(const std::optional<serum::Bytes>& snapshot, std::string& error, bool& trapped);
    std::optional<serum::Bytes> load_snapshot() const;
    void save_snapshot(const serum::Bytes& bytes) const;
    void save_bad_snapshot(const serum::Bytes& bytes) const;
    void notify(const std::string& message);
    void diagnostic(const std::string& message);
    void post(std::function<void()> fn);
    void watchdog_loop();
    void watch_begin(const serum::Event& event);
    void watch_end();

    Callbacks callbacks_;
    std::filesystem::path storage_dir_;
    std::uint64_t watchdog_ms_;
    std::function<void(std::function<void()>)> poster_;

    std::shared_ptr<serum::EffectRegistry> registry_;
    std::unique_ptr<serum::EffectExecutor> effects_;
    std::unique_ptr<serum::CoreSession> session_;
    serum::RecoveryPolicy recovery_;
    serum::Frame frame_;
    bool has_frame_ = false;
    bool started_ = false;
    std::string startup_error_;
    std::string host_locale_ = "en-US";
    std::string host_appearance_ = "light";
    std::map<std::string, serum::FieldSyncModel> fields_;
    std::optional<serum::Bytes> pending_persist_;
    std::set<std::string> views_{"reference.status"};

    // Watchdog: detects a dispatch that runs past the budget on the UI thread.
    std::atomic<bool> watch_stop_{false};
    std::atomic<bool> watch_active_{false};
    std::atomic<bool> watch_busy_{false};
    std::atomic<long long> watch_started_ms_{0};
    std::atomic<bool> watch_flag_{false};
    std::string watch_node_;
    std::mutex watch_mu_;
    std::thread watchdog_thread_;
};

}  // namespace serumwin
