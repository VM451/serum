#include "render_widgets.hpp"

#include <algorithm>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

using serum_linux::ChoiceBinding;
using serum_linux::HostAction;
using serum_linux::is_alive;
using serum_linux::prop;
using serum_linux::set_accessible_label;

struct ListRowBinding {
    LinuxHost* host = nullptr;
    std::weak_ptr<bool> alive;
    std::string id;
    std::vector<std::string> keys;
};

void apply_button_style(GtkWidget* widget, const serum::Node& node) {
    const std::string role = prop(node, "role", "normal");
    const std::string emphasis = prop(node, "emphasis", "normal");
    if (role == "primary") gtk_widget_add_css_class(widget, "suggested-action");
    else if (role == "destructive") gtk_widget_add_css_class(widget, "destructive-action");
    if (emphasis == "quiet") gtk_widget_add_css_class(widget, "flat");
    const std::string shortcut = prop(node, "shortcut");
    if (!shortcut.empty()) gtk_widget_set_tooltip_text(widget, shortcut.c_str());
}

void on_click(GtkWidget* widget, LinuxHost* host, serum::Event event) {
    auto* action = new HostAction{host, host->alive_token(), std::move(event), true};
    g_signal_connect_data(
        widget, "clicked",
        G_CALLBACK(+[](GtkButton*, gpointer data) {
            auto* action = static_cast<HostAction*>(data);
            if (is_alive(action->alive)) action->host->schedule(action->event, action->repaint);
        }),
        action, +[](gpointer data, GClosure*) { delete static_cast<HostAction*>(data); }, GConnectFlags(0));
}

GtkWidget* make_button(LinuxHost* host, const std::string& label, serum::Event event) {
    GtkWidget* widget = gtk_button_new_with_label(label.c_str());
    on_click(widget, host, std::move(event));
    return widget;
}

GtkWidget* build_menu_button(LinuxHost* host, const serum::Node& node) {
    GtkWidget* menu_button = gtk_menu_button_new();
    gtk_menu_button_set_icon_name(GTK_MENU_BUTTON(menu_button), "open-menu-symbolic");
    set_accessible_label(menu_button, "Menu");
    gtk_widget_set_tooltip_text(menu_button, "Menu");

    GMenu* menu = g_menu_new();
    GSimpleActionGroup* group = g_simple_action_group_new();
    size_t index = 0;
    for (const auto& child : node.children) {
        if (child.kind != serum::NodeKind::MenuItem) continue;
        const std::string action_name = "item-" + std::to_string(index++);
        const std::string full_name = "serum-menu." + action_name;
        GSimpleAction* action = g_simple_action_new(action_name.c_str(), nullptr);
        auto* binding = new HostAction{host, host->alive_token(), serum::Event::press(child.id), true};
        g_signal_connect_data(
            action, "activate",
            G_CALLBACK(+[](GSimpleAction*, GVariant*, gpointer data) {
                auto* binding = static_cast<HostAction*>(data);
                if (is_alive(binding->alive)) binding->host->schedule(binding->event, binding->repaint);
            }),
            binding, +[](gpointer data, GClosure*) { delete static_cast<HostAction*>(data); }, GConnectFlags(0));
        g_action_map_add_action(G_ACTION_MAP(group), G_ACTION(action));
        g_object_unref(action);
        g_menu_append(menu, prop(child, "label").c_str(), full_name.c_str());
    }
    gtk_widget_insert_action_group(menu_button, "serum-menu", G_ACTION_GROUP(group));
    gtk_menu_button_set_menu_model(GTK_MENU_BUTTON(menu_button), G_MENU_MODEL(menu));
    g_object_unref(group);
    g_object_unref(menu);
    return menu_button;
}

const serum::Node* find_first(const serum::Node& node, serum::NodeKind kind) {
    if (node.kind == kind) return &node;
    for (const auto& child : node.children) {
        if (const auto* hit = find_first(child, kind)) return hit;
    }
    return nullptr;
}

void attach_pulse_timer(GtkWidget* progress) {
    auto* timer_id = new guint(0);
    *timer_id = g_timeout_add(
        120,
        +[](gpointer data) -> gboolean {
            gtk_progress_bar_pulse(GTK_PROGRESS_BAR(data));
            return G_SOURCE_CONTINUE;
        },
        progress);
    g_object_set_data_full(
        G_OBJECT(progress), "serum-pulse-timer", timer_id, +[](gpointer data) {
            auto* id = static_cast<guint*>(data);
            if (*id != 0) {
                guint remove_id = *id;
                *id = 0;
                g_source_remove(remove_id);
            }
            delete id;
        });
    g_signal_connect(
        progress, "destroy",
        G_CALLBACK(+[](GtkWidget* widget, gpointer) {
            g_object_set_data(G_OBJECT(widget), "serum-pulse-timer", nullptr);
        }),
        nullptr);
}

}  // namespace

GtkWidget* LinuxHost::render_node(const serum::Node& node) {
    using K = serum::NodeKind;
    if (node.kind == K::Root || node.kind == K::Stack || node.kind == K::Toolbar) {
        const bool horizontal = node.kind == K::Toolbar || prop(node, "direction") == "horizontal";
        constexpr int spacing[] = {0, 4, 8, 12, 16, 24, 32};
        const size_t step = std::min<uint64_t>(node.props.u64("spacing").value_or(2), 6);
        GtkWidget* box = gtk_box_new(horizontal ? GTK_ORIENTATION_HORIZONTAL : GTK_ORIENTATION_VERTICAL, spacing[step]);
        if (node.kind == K::Toolbar) gtk_widget_add_css_class(box, "toolbar");
        if (node.id.rfind("screen.", 0) == 0) {
            gtk_widget_set_margin_start(box, 16);
            gtk_widget_set_margin_end(box, 16);
            gtk_widget_set_margin_top(box, 16);
            gtk_widget_set_margin_bottom(box, 16);
        }
        for (const auto& child : node.children) {
            if (child.kind != K::Dialog && child.kind != K::Sheet) gtk_box_append(GTK_BOX(box), render_node(child));
        }
        return box;
    }
    if (node.kind == K::Menu) return build_menu_button(this, node);
    if (node.kind == K::Text) {
        GtkWidget* label = gtk_label_new(prop(node, "text").c_str());
        gtk_label_set_xalign(GTK_LABEL(label), 0);
        gtk_label_set_wrap(GTK_LABEL(label), TRUE);
        gtk_label_set_selectable(GTK_LABEL(label), TRUE);
        const std::string style = prop(node, "style", "body");
        if (style == "title") gtk_widget_add_css_class(label, "title-1");
        else if (style == "subtitle") gtk_widget_add_css_class(label, "title-2");
        else if (style == "headline") gtk_widget_add_css_class(label, "heading");
        else if (style == "caption") gtk_widget_add_css_class(label, "caption");
        else if (style == "mono") gtk_widget_add_css_class(label, "monospace");
        return label;
    }
    if (node.kind == K::Custom) {
        const std::string name = prop(node, "name");
        if (name != "reference.status") {
            throw std::runtime_error("Missing custom view '" + name + "' for platform linux");
        }
        const std::string state = prop(node, "state", "ok");
        const std::string label_text = prop(node, "label", "Status");
        const std::string detail = prop(node, "detail");
        const std::string summary = detail.empty() ? state : (state + ": " + detail);
        GtkWidget* row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
        GtkWidget* status_label = gtk_label_new(summary.c_str());
        gtk_label_set_xalign(GTK_LABEL(status_label), 0);
        if (state == "error") gtk_widget_add_css_class(status_label, "error");
        else if (state == "busy") gtk_widget_add_css_class(status_label, "accent");
        else gtk_widget_add_css_class(status_label, "success");
        set_accessible_label(row, prop(node, "accessibility_label", label_text.c_str()));
        gtk_box_append(GTK_BOX(row), status_label);
        return row;
    }
    if (node.kind == K::Button || node.kind == K::ToolbarItem || node.kind == K::MenuItem) {
        GtkWidget* widget = make_button(this, prop(node, "label"), serum::Event::press(node.id));
        apply_button_style(widget, node);
        gtk_widget_set_sensitive(widget, node.props.bool_value("enabled").value_or(true));
        return widget;
    }
    if (node.kind == K::TextField || node.kind == K::SecureField) {
        GtkWidget* box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
        GtkWidget* label = gtk_label_new(prop(node, "label").c_str());
        gtk_label_set_xalign(GTK_LABEL(label), 0);
        GtkWidget* entry = acquire_entry(node);
        gtk_label_set_mnemonic_widget(GTK_LABEL(label), entry);
        gtk_box_append(GTK_BOX(box), label);
        gtk_box_append(GTK_BOX(box), entry);
        return box;
    }
    if (node.kind == K::Toggle) {
        GtkWidget* check = gtk_check_button_new_with_label(prop(node, "label").c_str());
        gtk_check_button_set_active(GTK_CHECK_BUTTON(check), node.props.bool_value("checked").value_or(false));
        auto* action = new HostAction{this, alive_, serum::Event::change(node.id, {}), true};
        g_signal_connect_data(
            check, "toggled",
            G_CALLBACK(+[](GtkCheckButton* check, gpointer data) {
                auto* action = static_cast<HostAction*>(data);
                if (!is_alive(action->alive) || action->host->suppress_events()) return;
                serum::Props payload;
                payload.set_bool("checked", gtk_check_button_get_active(check));
                action->host->schedule(serum::Event::change(action->event.node, std::move(payload)));
            }),
            action, +[](gpointer data, GClosure*) { delete static_cast<HostAction*>(data); }, GConnectFlags(0));
        return check;
    }
    if (node.kind == K::Picker || node.kind == K::Navigation) {
        const char* key = node.kind == K::Picker ? "options" : "items";
        auto options = node.props.table(key).value_or(std::vector<serum::Props>{});
        GtkStringList* strings = gtk_string_list_new(nullptr);
        auto path = node.props.strs("path").value_or(std::vector<std::string>{});
        const std::string value = node.kind == K::Picker ? prop(node, "selected") : (path.empty() ? "" : path.front());
        auto* binding = new ChoiceBinding{this, alive_, node.id, value, {}};
        guint selected = GTK_INVALID_LIST_POSITION;
        for (const auto& option : options) {
            const auto item_key = option.str("key").value_or("");
            gtk_string_list_append(strings, option.str("label").value_or(item_key).c_str());
            if (item_key == value) selected = static_cast<guint>(binding->keys.size());
            binding->keys.push_back(item_key);
        }
        GtkWidget* dropdown = gtk_drop_down_new(G_LIST_MODEL(strings), nullptr);
        gtk_drop_down_set_selected(GTK_DROP_DOWN(dropdown), selected);
        g_signal_connect_data(
            dropdown, "notify::selected",
            G_CALLBACK(+[](GObject* object, GParamSpec*, gpointer data) {
                auto* binding = static_cast<ChoiceBinding*>(data);
                if (!is_alive(binding->alive) || binding->host->suppress_events()) return;
                guint index = gtk_drop_down_get_selected(GTK_DROP_DOWN(object));
                if (index >= binding->keys.size() || binding->keys[index] == binding->current_key) return;
                binding->current_key = binding->keys[index];
                binding->host->schedule(serum::Event::select(binding->id, binding->current_key));
            }),
            binding, +[](gpointer data, GClosure*) { delete static_cast<ChoiceBinding*>(data); }, GConnectFlags(0));
        if (node.kind == K::Picker) {
            GtkWidget* row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
            GtkWidget* label = gtk_label_new(prop(node, "label").c_str());
            gtk_label_set_mnemonic_widget(GTK_LABEL(label), dropdown);
            set_accessible_label(dropdown, prop(node, "label"));
            gtk_box_append(GTK_BOX(row), label);
            gtk_box_append(GTK_BOX(row), dropdown);
            return row;
        }
        GtkWidget* box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
        GtkWidget* bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
        gtk_widget_set_margin_start(bar, 16);
        gtk_widget_set_margin_end(bar, 16);
        gtk_widget_set_margin_top(bar, 8);
        if (path.size() > 1) gtk_box_append(GTK_BOX(bar), make_button(this, "Back", serum::Event::back(node.id)));
        set_accessible_label(dropdown, "Navigation");
        gtk_box_append(GTK_BOX(bar), dropdown);
        gtk_box_append(GTK_BOX(box), bar);
        for (const auto& child : node.children) gtk_box_append(GTK_BOX(box), render_node(child));
        return box;
    }
    if (node.kind == K::List) {
        GtkWidget* box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
        const uint64_t first = node.props.u64("first").value_or(0);
        const uint64_t count = node.props.u64("count").value_or(0);
        const std::string selected_key = prop(node, "selected");
        const auto rows = node.props.table("rows").value_or(std::vector<serum::Props>{});
        GtkWidget* list = gtk_list_box_new();
        gtk_list_box_set_selection_mode(GTK_LIST_BOX(list), GTK_SELECTION_SINGLE);
        gtk_list_box_set_activate_on_single_click(GTK_LIST_BOX(list), TRUE);
        set_accessible_label(list, prop(node, "label"));
        auto* binding = new ListRowBinding{this, alive_, node.id, {}};
        int selected_index = -1;
        for (const auto& row : rows) {
            const std::string key = row.str("key").value_or("");
            GtkWidget* label = gtk_label_new(row.str("label").value_or(key).c_str());
            gtk_label_set_xalign(GTK_LABEL(label), 0);
            gtk_widget_set_margin_start(label, 8);
            gtk_widget_set_margin_end(label, 8);
            gtk_widget_set_margin_top(label, 6);
            gtk_widget_set_margin_bottom(label, 6);
            gtk_list_box_append(GTK_LIST_BOX(list), label);
            if (!selected_key.empty() && key == selected_key) selected_index = static_cast<int>(binding->keys.size());
            binding->keys.push_back(key);
        }
        if (selected_index >= 0) {
            gtk_list_box_select_row(GTK_LIST_BOX(list), gtk_list_box_get_row_at_index(GTK_LIST_BOX(list), selected_index));
        }
        g_signal_connect_data(
            list, "row-activated",
            G_CALLBACK(+[](GtkListBox*, GtkListBoxRow* row, gpointer data) {
                auto* binding = static_cast<ListRowBinding*>(data);
                if (!is_alive(binding->alive) || binding->host->suppress_events() || !row) return;
                const int index = gtk_list_box_row_get_index(row);
                if (index >= 0 && static_cast<size_t>(index) < binding->keys.size()) {
                    binding->host->schedule(serum::Event::select(binding->id, binding->keys[index]));
                }
            }),
            binding, +[](gpointer data, GClosure*) { delete static_cast<ListRowBinding*>(data); }, GConnectFlags(0));
        gtk_box_append(GTK_BOX(box), list);
        if (count > serum::proto::kListVirtualizeThreshold) {
            GtkWidget* controls = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
            const uint64_t step = serum::proto::kListDefaultVisible;
            const uint64_t prev_first = first > step ? first - step : 0;
            const uint64_t next_first = count > 0 ? std::min<uint64_t>(first + step, count - 1) : 0;
            GtkWidget* prev = make_button(this, "Previous rows", serum::Event::range(node.id, prev_first, step));
            GtkWidget* next = make_button(this, "Next rows", serum::Event::range(node.id, next_first, step));
            gtk_widget_set_sensitive(prev, first > 0);
            gtk_widget_set_sensitive(next, first < count && static_cast<uint64_t>(rows.size()) < count - first);
            gtk_box_append(GTK_BOX(controls), prev);
            gtk_box_append(GTK_BOX(controls), next);
            gtk_box_append(GTK_BOX(box), controls);
        }
        return box;
    }
    if (node.kind == K::Spacer) {
        GtkWidget* spacer = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
        gtk_widget_set_hexpand(spacer, TRUE);
        gtk_widget_set_vexpand(spacer, TRUE);
        return spacer;
    }
    if (node.kind == K::Scroll) {
        GtkWidget* scroller = gtk_scrolled_window_new();
        const std::string axis = prop(node, "axis", "vertical");
        const GtkPolicyType hpol = (axis == "horizontal" || axis == "both") ? GTK_POLICY_AUTOMATIC : GTK_POLICY_NEVER;
        const GtkPolicyType vpol = (axis == "vertical" || axis == "both") ? GTK_POLICY_AUTOMATIC : GTK_POLICY_NEVER;
        gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroller), hpol, vpol);
        GtkWidget* content = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
        for (const auto& child : node.children) gtk_box_append(GTK_BOX(content), render_node(child));
        gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroller), content);
        return scroller;
    }
    if (node.kind == K::Image) {
        const std::string asset = prop(node, "asset");
        const std::string alt = prop(node, "alt");
        const std::string size = prop(node, "size", "medium");
        GtkWidget* image = gtk_image_new_from_icon_name(asset.empty() ? "image-missing" : asset.c_str());
        const int pixels = size == "small" ? 32 : (size == "large" ? 128 : 64);
        if (size == "fill") gtk_widget_set_hexpand(image, TRUE);
        else gtk_image_set_pixel_size(GTK_IMAGE(image), pixels);
        set_accessible_label(image, alt);
        if (!alt.empty()) gtk_widget_set_tooltip_text(image, alt.c_str());
        return image;
    }
    if (node.kind == K::Progress) {
        GtkWidget* box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
        const std::string label_text = prop(node, "label");
        if (!label_text.empty()) {
            GtkWidget* caption = gtk_label_new(label_text.c_str());
            gtk_label_set_xalign(GTK_LABEL(caption), 0);
            gtk_widget_add_css_class(caption, "caption");
            gtk_box_append(GTK_BOX(box), caption);
        }
        GtkWidget* progress = gtk_progress_bar_new();
        set_accessible_label(progress, label_text);
        if (node.props.bool_value("indeterminate").value_or(false)) {
            attach_pulse_timer(progress);
        } else if (auto value = node.props.u64("value")) {
            gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(progress), std::min<uint64_t>(*value, 100) / 100.0);
        }
        gtk_box_append(GTK_BOX(box), progress);
        return box;
    }
    throw std::runtime_error(std::string("Linux renderer does not support node type: ") + serum::node_kind_name(node.kind));
}

void LinuxHost::render() {
    if (!frame_ || !window_ || !body_) return;
    suppress_events_ = true;
    gtk_window_set_title(window_, prop(frame_->root, "title", "Serum Reference").c_str());

    std::set<std::string> seen_entries;
    auto collect_entries = [&](auto& self, const serum::Node& node) -> void {
        if (node.kind == serum::NodeKind::TextField || node.kind == serum::NodeKind::SecureField) {
            seen_entries.insert(node.id);
        }
        for (const auto& child : node.children) self(self, child);
    };
    collect_entries(collect_entries, frame_->root);

    GtkWidget* replacement = nullptr;
    try {
        replacement = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
        for (const auto& child : frame_->root.children) {
            if (child.kind == serum::NodeKind::Toolbar || child.kind == serum::NodeKind::Menu ||
                child.kind == serum::NodeKind::Dialog || child.kind == serum::NodeKind::Sheet) {
                continue;
            }
            gtk_box_append(GTK_BOX(replacement), render_node(child));
        }
    } catch (const std::exception& error) {
        if (replacement) {
            g_object_ref_sink(replacement);
            g_object_unref(replacement);
        }
        suppress_events_ = false;
        show_error(error.what());
        return;
    }

    clear_header();
    if (header_) {
        for (const auto& child : frame_->root.children) {
            if (child.kind == serum::NodeKind::Toolbar) {
                for (const auto& item : child.children) {
                    if (item.kind != serum::NodeKind::ToolbarItem) continue;
                    GtkWidget* btn = make_button(this, prop(item, "label"), serum::Event::press(item.id));
                    apply_button_style(btn, item);
                    gtk_header_bar_pack_start(GTK_HEADER_BAR(header_), btn);
                    header_widgets_.push_back(btn);
                }
            } else if (child.kind == serum::NodeKind::Menu) {
                GtkWidget* menu_btn = build_menu_button(this, child);
                gtk_header_bar_pack_end(GTK_HEADER_BAR(header_), menu_btn);
                header_widgets_.push_back(menu_btn);
            }
        }
    }

    while (GtkWidget* child = gtk_widget_get_first_child(body_)) gtk_box_remove(GTK_BOX(body_), child);
    GtkWidget* scroll = gtk_scrolled_window_new();
    gtk_widget_set_vexpand(scroll, TRUE);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), replacement);
    gtk_box_append(GTK_BOX(body_), scroll);

    prune_entries(seen_entries);

    if (const serum::Node* dialog = find_first(frame_->root, serum::NodeKind::Dialog)) {
        close_sheet();
        show_dialog(*dialog);
    } else if (const serum::Node* sheet = find_first(frame_->root, serum::NodeKind::Sheet)) {
        close_dialog();
        show_sheet(*sheet);
    } else {
        close_dialog();
        close_sheet();
    }

    if (!focused_field_id_.empty()) {
        auto it = entries_.find(focused_field_id_);
        if (it != entries_.end()) gtk_widget_grab_focus(it->second.widget);
    }
    suppress_events_ = false;
}
