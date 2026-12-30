#include "render_widgets.hpp"

#include <algorithm>
#include <set>

namespace {

using serum_linux::HostAction;
using serum_linux::TextBinding;
using serum_linux::is_alive;
using serum_linux::prop;
using serum_linux::set_accessible_label;

void detach_widget(GtkWidget* widget) {
    GtkWidget* parent = gtk_widget_get_parent(widget);
    if (!parent) return;
    if (GTK_IS_BOX(parent)) gtk_box_remove(GTK_BOX(parent), widget);
    else gtk_widget_unparent(widget);
}

void disconnect_preedit(GtkEditable* delegate, gulong& handler) {
    if (delegate && handler && g_signal_handler_is_connected(delegate, handler)) {
        g_signal_handler_disconnect(delegate, handler);
    }
    handler = 0;
}

}  // namespace

void LinuxHost::on_text_changed(const std::string& id, const std::string& text) {
    if (suppress_events_ || !*alive_) return;
    auto& model = fields_[id];
    auto change = model.local_edit(text);
    if (!change) return;
    serum::Props payload;
    payload.set_str("text", change->text);
    payload.set_u64("revision", change->revision);
    schedule(serum::Event::change(id, std::move(payload)), false);
}

void LinuxHost::on_preedit_changed(const std::string& id, const char* preedit) {
    if (!*alive_) return;
    auto& model = fields_[id];
    if (preedit && preedit[0] != '\0') {
        model.begin_composition();
        return;
    }
    if (!model.composing()) return;
    auto it = entries_.find(id);
    const std::string current =
        it != entries_.end() ? std::string(gtk_editable_get_text(GTK_EDITABLE(it->second.widget))) : std::string();
    const serum::CompositionEnd end = model.end_composition(current);
    if (end.has_adopt) {
        if (it != entries_.end()) set_entry_text(it->second, end.adopt_text);
        return;
    }
    if (end.has_change) {
        serum::Props payload;
        payload.set_str("text", end.change.text);
        payload.set_u64("revision", end.change.revision);
        schedule(serum::Event::change(id, std::move(payload)), false);
    }
}

void LinuxHost::set_focused_field(const std::string& id, bool focused) {
    if (focused) {
        focused_field_id_ = id;
    } else if (focused_field_id_ == id) {
        focused_field_id_.clear();
    }
}

void LinuxHost::set_entry_text(EntryWidget& entry, const std::string& value) {
    GtkEditable* editable = GTK_EDITABLE(entry.widget);
    if (value == gtk_editable_get_text(editable)) return;
    const int position = gtk_editable_get_position(editable);
    const bool prev_suppress = suppress_events_;
    suppress_events_ = true;
    if (entry.changed_handler) g_signal_handler_block(entry.widget, entry.changed_handler);
    gtk_editable_set_text(editable, value.c_str());
    const int max_chars = static_cast<int>(g_utf8_strlen(value.c_str(), -1));
    gtk_editable_set_position(editable, std::clamp(position, 0, max_chars));
    if (entry.changed_handler) g_signal_handler_unblock(entry.widget, entry.changed_handler);
    suppress_events_ = prev_suppress;
}

GtkWidget* LinuxHost::acquire_entry(const serum::Node& node) {
    const bool secure = node.kind == serum::NodeKind::SecureField;
    auto existing = entries_.find(node.id);
    if (existing != entries_.end() && existing->second.secure != secure) {
        disconnect_preedit(existing->second.delegate, existing->second.preedit_handler);
        g_clear_object(&existing->second.widget);
        entries_.erase(existing);
        existing = entries_.end();
    }
    if (existing == entries_.end()) {
        EntryWidget entry;
        entry.secure = secure;
        entry.widget = secure ? gtk_password_entry_new() : gtk_entry_new();
        g_object_ref_sink(entry.widget);

        auto* text_binding = new TextBinding{this, alive_, node.id, secure};
        entry.changed_handler = g_signal_connect_data(
            entry.widget, "changed",
            G_CALLBACK(+[](GtkEditable* editable, gpointer data) {
                auto* binding = static_cast<TextBinding*>(data);
                if (is_alive(binding->alive) && !binding->host->suppress_events()) {
                    binding->host->on_text_changed(binding->id, gtk_editable_get_text(editable));
                }
            }),
            text_binding, +[](gpointer data, GClosure*) { delete static_cast<TextBinding*>(data); }, GConnectFlags(0));

        entry.delegate = gtk_editable_get_delegate(GTK_EDITABLE(entry.widget));
        if (entry.delegate && g_signal_lookup("preedit-changed", G_OBJECT_TYPE(entry.delegate)) != 0) {
            auto* preedit_binding = new TextBinding{this, alive_, node.id, secure};
            entry.preedit_handler = g_signal_connect_data(
                entry.delegate, "preedit-changed",
                G_CALLBACK(+[](GtkWidget*, const char* preedit, gpointer data) {
                    auto* binding = static_cast<TextBinding*>(data);
                    if (is_alive(binding->alive)) binding->host->on_preedit_changed(binding->id, preedit);
                }),
                preedit_binding, +[](gpointer data, GClosure*) { delete static_cast<TextBinding*>(data); }, GConnectFlags(0));
        }

        auto* submit = new HostAction{this, alive_, serum::Event::submit(node.id), true};
        g_signal_connect_data(
            entry.widget, "activate",
            G_CALLBACK(+[](GtkWidget*, gpointer data) {
                auto* action = static_cast<HostAction*>(data);
                if (is_alive(action->alive)) action->host->schedule(action->event, action->repaint);
            }),
            submit, +[](gpointer data, GClosure*) { delete static_cast<HostAction*>(data); }, GConnectFlags(0));

        GtkEventController* focus = gtk_event_controller_focus_new();
        auto* enter_binding = new TextBinding{this, alive_, node.id, secure};
        g_signal_connect_data(
            focus, "enter",
            G_CALLBACK(+[](GtkEventControllerFocus*, gpointer data) {
                auto* binding = static_cast<TextBinding*>(data);
                if (!is_alive(binding->alive) || binding->host->suppress_events()) return;
                const bool changed_focus = binding->host->focused_field() != binding->id;
                binding->host->set_focused_field(binding->id, true);
                if (!binding->secure && changed_focus) {
                    binding->host->schedule(serum::Event::focus(binding->id), false);
                }
            }),
            enter_binding, +[](gpointer data, GClosure*) { delete static_cast<TextBinding*>(data); }, GConnectFlags(0));
        auto* leave_binding = new TextBinding{this, alive_, node.id, secure};
        g_signal_connect_data(
            focus, "leave",
            G_CALLBACK(+[](GtkEventControllerFocus*, gpointer data) {
                auto* binding = static_cast<TextBinding*>(data);
                if (is_alive(binding->alive) && !binding->host->suppress_events()) {
                    binding->host->set_focused_field(binding->id, false);
                }
            }),
            leave_binding, +[](gpointer data, GClosure*) { delete static_cast<TextBinding*>(data); }, GConnectFlags(0));
        gtk_widget_add_controller(entry.widget, focus);

        existing = entries_.emplace(node.id, entry).first;
    } else {
        detach_widget(existing->second.widget);
    }

    EntryWidget& entry = existing->second;
    set_accessible_label(entry.widget, prop(node, "label"));
    g_object_set(entry.widget, "placeholder-text", prop(node, "placeholder").c_str(), nullptr);
    gtk_widget_set_sensitive(entry.widget, node.props.bool_value("enabled").value_or(true));
    const auto model_it = fields_.find(node.id);
    if (model_it != fields_.end() && !model_it->second.composing()) {
        set_entry_text(entry, model_it->second.text());
    }
    return entry.widget;
}

void LinuxHost::prune_entries(const std::set<std::string>& seen_entries) {
    for (auto it = entries_.begin(); it != entries_.end();) {
        if (!seen_entries.count(it->first)) {
            disconnect_preedit(it->second.delegate, it->second.preedit_handler);
            g_clear_object(&it->second.widget);
            it = entries_.erase(it);
        } else {
            ++it;
        }
    }
}

void LinuxHost::clear_widget_caches() {
    clear_header();
    if (body_) {
        while (GtkWidget* child = gtk_widget_get_first_child(body_)) gtk_box_remove(GTK_BOX(body_), child);
    }
    for (auto& item : entries_) {
        disconnect_preedit(item.second.delegate, item.second.preedit_handler);
        g_clear_object(&item.second.widget);
    }
    entries_.clear();
}

void LinuxHost::clear_header() {
    if (header_) {
        for (GtkWidget* widget : header_widgets_) gtk_header_bar_remove(GTK_HEADER_BAR(header_), widget);
    }
    header_widgets_.clear();
}
