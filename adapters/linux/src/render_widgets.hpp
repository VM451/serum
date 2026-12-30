#pragma once

#include "host.hpp"

#include <memory>
#include <string>
#include <vector>

namespace serum_linux {

struct HostAction {
    LinuxHost* host = nullptr;
    std::weak_ptr<bool> alive;
    serum::Event event;
    bool repaint = true;
};

struct TextBinding {
    LinuxHost* host = nullptr;
    std::weak_ptr<bool> alive;
    std::string id;
    bool secure = false;
};

struct ChoiceBinding {
    LinuxHost* host = nullptr;
    std::weak_ptr<bool> alive;
    std::string id;
    std::string current_key;
    std::vector<std::string> keys;
};

inline bool is_alive(const std::weak_ptr<bool>& token) {
    auto alive = token.lock();
    return alive && *alive;
}

inline std::string prop(const serum::Node& node, const char* key, const char* fallback = "") {
    return node.props.str(key).value_or(fallback);
}

inline void set_accessible_label(GtkWidget* widget, const std::string& label) {
    if (label.empty()) return;
    gtk_accessible_update_property(GTK_ACCESSIBLE(widget), GTK_ACCESSIBLE_PROPERTY_LABEL, label.c_str(), -1);
}

}  // namespace serum_linux
