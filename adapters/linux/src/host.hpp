#pragma once

#include "async_effects.hpp"
#include "field_sync.hpp"
#include "reconciler.hpp"
#include "recovery.hpp"
#include "session.hpp"

#include <gtk/gtk.h>

#include <cstdint>
#include <deque>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

class LinuxHost {
public:
    explicit LinuxHost(GtkApplication* application);
    ~LinuxHost();

    LinuxHost(const LinuxHost&) = delete;
    LinuxHost& operator=(const LinuxHost&) = delete;

    void start();
    void shutdown();
    void dispatch(const serum::Event& event, bool repaint = true);
    void schedule(serum::Event event, bool repaint = true);
    std::weak_ptr<bool> alive_token() const { return alive_; }

    GtkWidget* render_node(const serum::Node& node);
    void show_dialog(const serum::Node& node);
    void close_dialog();
    void show_sheet(const serum::Node& node);
    void close_sheet();
    void render();
    void show_error(const std::string& message);

    void on_text_changed(const std::string& id, const std::string& text);
    void on_preedit_changed(const std::string& id, const char* preedit);
    void on_window_destroyed();
    void on_sheet_destroyed();
    void set_focused_field(const std::string& id, bool focused);
    const std::string& focused_field() const { return focused_field_id_; }
    bool suppress_events() const { return suppress_events_; }

    GtkWindow* window() const { return window_; }

private:
    struct EntryWidget {
        GtkWidget* widget = nullptr;
        GtkEditable* delegate = nullptr;
        gulong changed_handler = 0;
        gulong preedit_handler = 0;
        bool secure = false;
    };

    struct QueuedEvent {
        serum::Event event;
        bool repaint = true;
    };

    void start_async_effects();
    void execute_effect(const serum::Effect& effect);
    void execute_storage_effect(const serum::Effect& effect, serum::Props& result, std::string& status);
    void recover_from_trap();
    bool try_restart(const std::optional<serum::Bytes>& snapshot, std::string& error, bool& trapped);
    void sync_fields(const serum::Node& root);
    void clear_widget_caches();
    void clear_header();
    GtkWidget* acquire_entry(const serum::Node& node);
    void prune_entries(const std::set<std::string>& seen_entries);
    void set_entry_text(EntryWidget& entry, const std::string& value);
    void persist_snapshot();
    void write_file_private(const char* name, const serum::Bytes& bytes) const;
    std::optional<serum::Bytes> read_snapshot() const;
    std::string data_path(const char* name) const;
    serum::HostInfo make_host_info() const;

    GtkApplication* application_;
    GtkWindow* window_ = nullptr;
    GtkWidget* header_ = nullptr;
    GtkWidget* body_ = nullptr;
    GtkWindow* sheet_window_ = nullptr;
    std::vector<GtkWidget*> header_widgets_;
    GCancellable* dialog_cancel_ = nullptr;

    std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
    std::unique_ptr<serum::CoreSession> session_;
    std::unique_ptr<AsyncEffects> async_effects_;
    serum::Reconciler reconciler_;
    serum::RecoveryPolicy recovery_;
    std::optional<serum::Frame> frame_;
    std::optional<serum::Bytes> pending_snapshot_;
    std::set<uint64_t> sync_completed_;
    std::map<std::string, serum::FieldSyncModel> fields_;
    std::map<std::string, EntryWidget> entries_;
    std::deque<QueuedEvent> pending_events_;
    bool dispatching_ = false;
    bool suppress_events_ = false;
    bool shut_down_ = false;
    std::string dialog_id_;
    std::string sheet_id_;
    std::string focused_field_id_;
};
