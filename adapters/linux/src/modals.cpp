#include "render_widgets.hpp"

#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using serum_linux::ChoiceBinding;
using serum_linux::TextBinding;
using serum_linux::is_alive;
using serum_linux::prop;

}  // namespace

void LinuxHost::close_dialog() {
    if (dialog_cancel_) {
        g_cancellable_cancel(dialog_cancel_);
        g_clear_object(&dialog_cancel_);
    }
    dialog_id_.clear();
}

void LinuxHost::show_dialog(const serum::Node& node) {
    if (dialog_id_ == node.id) return;
    close_dialog();
    dialog_id_ = node.id;
    dialog_cancel_ = g_cancellable_new();
    GtkAlertDialog* alert = gtk_alert_dialog_new("%s", prop(node, "title").c_str());
    gtk_alert_dialog_set_detail(alert, prop(node, "message").c_str());
    const auto actions = node.props.table("actions").value_or(std::vector<serum::Props>{});
    auto* binding = new ChoiceBinding{this, alive_, node.id, "", {}};
    std::vector<std::string> labels;
    std::vector<const char*> pointers;
    int cancel_index = -1;
    int default_index = -1;
    for (size_t i = 0; i < actions.size(); ++i) {
        const std::string key = actions[i].str("key").value_or("");
        const std::string role = actions[i].str("role").value_or("normal");
        binding->keys.push_back(key);
        labels.push_back(actions[i].str("label").value_or(key));
        if (key == "cancel") cancel_index = static_cast<int>(i);
        if (role == "primary" && default_index < 0) default_index = static_cast<int>(i);
    }
    if (cancel_index < 0 && actions.size() == 1 && binding->keys[0] == "ok") cancel_index = 0;
    for (const auto& label : labels) pointers.push_back(label.c_str());
    pointers.push_back(nullptr);
    gtk_alert_dialog_set_buttons(alert, pointers.data());
    gtk_alert_dialog_set_cancel_button(alert, cancel_index);
    if (default_index >= 0) gtk_alert_dialog_set_default_button(alert, default_index);
    gtk_alert_dialog_choose(
        alert, window_, dialog_cancel_,
        +[](GObject* source, GAsyncResult* result, gpointer data) {
            std::unique_ptr<ChoiceBinding> binding(static_cast<ChoiceBinding*>(data));
            GError* error = nullptr;
            const int choice = gtk_alert_dialog_choose_finish(GTK_ALERT_DIALOG(source), result, &error);
            const bool cancelled = g_error_matches(error, G_IO_ERROR, G_IO_ERROR_CANCELLED);
            g_clear_error(&error);
            if (cancelled || !is_alive(binding->alive)) return;
            if (choice >= 0 && static_cast<size_t>(choice) < binding->keys.size()) {
                binding->host->schedule(serum::Event::action(binding->id, binding->keys[choice]));
            } else {
                binding->host->schedule(serum::Event::dismiss(binding->id));
            }
        },
        binding);
    g_object_unref(alert);
}

void LinuxHost::close_sheet() {
    if (sheet_window_) {
        GtkWindow* closing = sheet_window_;
        sheet_window_ = nullptr;
        gtk_window_destroy(closing);
    }
    sheet_id_.clear();
}

void LinuxHost::show_sheet(const serum::Node& node) {
    if (sheet_id_ != node.id || !sheet_window_) {
        close_sheet();
        sheet_id_ = node.id;
        sheet_window_ = GTK_WINDOW(gtk_window_new());
        gtk_window_set_transient_for(sheet_window_, window_);
        gtk_window_set_modal(sheet_window_, TRUE);
        gtk_window_set_default_size(sheet_window_, 480, 360);
        auto* close_binding = new TextBinding{this, alive_, node.id, false};
        g_signal_connect_data(
            sheet_window_, "close-request",
            G_CALLBACK(+[](GtkWindow*, gpointer data) -> gboolean {
                auto* binding = static_cast<TextBinding*>(data);
                if (is_alive(binding->alive)) binding->host->schedule(serum::Event::dismiss(binding->id));
                return TRUE;
            }),
            close_binding, +[](gpointer data, GClosure*) { delete static_cast<TextBinding*>(data); }, GConnectFlags(0));
        auto* destroy_binding = new TextBinding{this, alive_, node.id, false};
        g_signal_connect_data(
            sheet_window_, "destroy",
            G_CALLBACK(+[](GtkWidget*, gpointer data) {
                auto* binding = static_cast<TextBinding*>(data);
                if (is_alive(binding->alive)) binding->host->on_sheet_destroyed();
            }),
            destroy_binding, +[](gpointer data, GClosure*) { delete static_cast<TextBinding*>(data); }, GConnectFlags(0));
    }
    gtk_window_set_title(sheet_window_, prop(node, "title", "Sheet").c_str());
    GtkWidget* content = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_set_margin_start(content, 16);
    gtk_widget_set_margin_end(content, 16);
    gtk_widget_set_margin_top(content, 16);
    gtk_widget_set_margin_bottom(content, 16);
    try {
        for (const auto& child : node.children) gtk_box_append(GTK_BOX(content), render_node(child));
    } catch (const std::exception& error) {
        g_object_ref_sink(content);
        g_object_unref(content);
        show_error(error.what());
        return;
    }
    gtk_window_set_child(sheet_window_, content);
    gtk_window_present(sheet_window_);
}
