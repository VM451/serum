#include "protocol.hpp"

#include <algorithm>

namespace serum {

Value Value::make_bool(bool v) { Value x; x.kind = Kind::Bool; x.b = v; return x; }
Value Value::make_u64(uint64_t v) { Value x; x.kind = Kind::U64; x.u = v; return x; }
Value Value::make_i64(int64_t v) { Value x; x.kind = Kind::I64; x.i = v; return x; }
Value Value::make_str(const std::string& v) { Value x; x.kind = Kind::Str; x.s = v; return x; }
Value Value::make_bytes(const Bytes& v) { Value x; x.kind = Kind::Bytes; x.bytes = v; return x; }
Value Value::make_str_list(std::vector<std::string> v) { Value x; x.kind = Kind::StrList; x.strs = std::move(v); return x; }
Value Value::make_u64_list(std::vector<uint64_t> v) { Value x; x.kind = Kind::U64List; x.u64s = std::move(v); return x; }
Value Value::make_table(std::vector<Props> v) { Value x; x.kind = Kind::Table; x.table = std::move(v); return x; }
Value Value::make_nested(const Props& v) { Value x; x.kind = Kind::Nested; x.nested = std::make_shared<Props>(v); return x; }

bool Value::operator==(const Value& other) const {
    if (kind != other.kind) return false;
    switch (kind) {
        case Kind::Bool: return b == other.b;
        case Kind::U64: return u == other.u;
        case Kind::I64: return i == other.i;
        case Kind::Str: return s == other.s;
        case Kind::Bytes: return bytes == other.bytes;
        case Kind::StrList: return strs == other.strs;
        case Kind::U64List: return u64s == other.u64s;
        case Kind::Table: return table == other.table;
        case Kind::Nested: {
            const Props empty;
            const Props& a = nested ? *nested : empty;
            const Props& c = other.nested ? *other.nested : empty;
            return a == c;
        }
    }
    return false;
}

const Value* Props::find(const std::string& key) const {
    for (const auto& e : entries) {
        if (e.first == key) return &e.second;  // first entry wins, like the core
    }
    return nullptr;
}

Value* Props::find(const std::string& key) {
    for (auto& e : entries) {
        if (e.first == key) return &e.second;
    }
    return nullptr;
}

void Props::set(const std::string& key, Value value) {
    if (Value* existing = find(key)) {
        *existing = std::move(value);
    } else {
        entries.emplace_back(key, std::move(value));
    }
}

std::optional<std::string> Props::str(const std::string& key) const {
    const Value* v = find(key);
    if (!v || v->kind != Value::Kind::Str) return std::nullopt;
    return v->s;
}

std::optional<uint64_t> Props::u64(const std::string& key) const {
    const Value* v = find(key);
    if (!v || v->kind != Value::Kind::U64) return std::nullopt;
    return v->u;
}

std::optional<int64_t> Props::i64(const std::string& key) const {
    const Value* v = find(key);
    if (!v || v->kind != Value::Kind::I64) return std::nullopt;
    return v->i;
}

std::optional<bool> Props::bool_value(const std::string& key) const {
    const Value* v = find(key);
    if (!v || v->kind != Value::Kind::Bool) return std::nullopt;
    return v->b;
}

std::optional<std::vector<std::string>> Props::strs(const std::string& key) const {
    const Value* v = find(key);
    if (!v || v->kind != Value::Kind::StrList) return std::nullopt;
    return v->strs;
}

std::optional<std::vector<uint64_t>> Props::u64s(const std::string& key) const {
    const Value* v = find(key);
    if (!v || v->kind != Value::Kind::U64List) return std::nullopt;
    return v->u64s;
}

std::optional<std::vector<Props>> Props::table(const std::string& key) const {
    const Value* v = find(key);
    if (!v || v->kind != Value::Kind::Table) return std::nullopt;
    return v->table;
}

const char* node_kind_name(NodeKind kind) {
    switch (kind) {
        case NodeKind::Root: return "root";
        case NodeKind::Text: return "text";
        case NodeKind::Button: return "button";
        case NodeKind::TextField: return "textField";
        case NodeKind::SecureField: return "secureField";
        case NodeKind::Toggle: return "toggle";
        case NodeKind::Picker: return "picker";
        case NodeKind::List: return "list";
        case NodeKind::Stack: return "stack";
        case NodeKind::Spacer: return "spacer";
        case NodeKind::Scroll: return "scroll";
        case NodeKind::Image: return "image";
        case NodeKind::Progress: return "progress";
        case NodeKind::Dialog: return "dialog";
        case NodeKind::Sheet: return "sheet";
        case NodeKind::Toolbar: return "toolbar";
        case NodeKind::ToolbarItem: return "toolbarItem";
        case NodeKind::Menu: return "menu";
        case NodeKind::MenuItem: return "menuItem";
        case NodeKind::Navigation: return "navigation";
        case NodeKind::Custom: return "custom";
    }
    return "unknown";
}

const char* event_kind_name(EventKind kind) {
    switch (kind) {
        case EventKind::Press: return "press";
        case EventKind::Change: return "change";
        case EventKind::Submit: return "submit";
        case EventKind::Focus: return "focus";
        case EventKind::Select: return "select";
        case EventKind::Range: return "range";
        case EventKind::Dismiss: return "dismiss";
        case EventKind::Action: return "action";
        case EventKind::Back: return "back";
        case EventKind::Lifecycle: return "lifecycle";
        case EventKind::EffectResult: return "effect_result";
        case EventKind::DebugTrap: return "debug_trap";
    }
    return "unknown";
}

std::optional<NodeKind> node_kind_from_tag(uint8_t tag) {
    if (tag >= 1 && tag <= 21) return static_cast<NodeKind>(tag);
    return std::nullopt;
}

std::optional<EventKind> event_kind_from_tag(uint8_t tag) {
    if (tag >= 1 && tag <= 12) return static_cast<EventKind>(tag);
    return std::nullopt;
}

const Node* Node::find(const std::string& target) const {
    if (id == target) return this;
    for (const auto& child : children) {
        if (const Node* hit = child.find(target)) return hit;
    }
    return nullptr;
}

size_t Node::node_count() const {
    size_t total = 1;
    for (const auto& child : children) total += child.node_count();
    return total;
}

}  // namespace serum
