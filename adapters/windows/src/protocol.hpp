// Serum protocol types (C++17, platform independent).
// Mirrors core/src/protocol.blood and abi/PROTOCOL.md.
#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace serum {

using Bytes = std::vector<uint8_t>;

namespace proto {
inline constexpr uint8_t kVersion = 1;
inline constexpr uint16_t kSnapshotSchemaVersion = 2;
inline constexpr uint64_t kListVirtualizeThreshold = 200;
inline constexpr uint64_t kListDefaultVisible = 20;
inline constexpr uint64_t kListOverscan = 10;
inline constexpr size_t kMaxFrameNodes = 10000;
inline constexpr int kMaxNodeDepth = 64;
inline constexpr int kMaxPropsDepth = 16;
inline constexpr uint64_t kWatchdogMs = 2000;
inline constexpr uint64_t kMinEffectTimeoutMs = 1;
inline constexpr uint64_t kMaxEffectTimeoutMs = 600000;
inline constexpr const char* kEffectHTTPRequest = "http.request";
inline constexpr const char* kEffectStorageGet = "storage.get";
inline constexpr const char* kEffectStorageSet = "storage.set";
inline constexpr const char* kEffectStorageRemove = "storage.remove";
inline constexpr const char* kEffectSecretGet = "secret.get";
inline constexpr const char* kEffectSecretSet = "secret.set";
inline constexpr const char* kEffectSecretDelete = "secret.delete";
}  // namespace proto

struct Props;

struct Value {
    enum class Kind { Bool, U64, I64, Str, Bytes, StrList, U64List, Table, Nested };
    Kind kind = Kind::Bool;
    bool b = false;
    uint64_t u = 0;
    int64_t i = 0;
    std::string s;
    Bytes bytes;
    std::vector<std::string> strs;
    std::vector<uint64_t> u64s;
    std::vector<Props> table;
    std::shared_ptr<Props> nested;

    static Value make_bool(bool v);
    static Value make_u64(uint64_t v);
    static Value make_i64(int64_t v);
    static Value make_str(const std::string& v);
    static Value make_bytes(const Bytes& v);
    static Value make_str_list(std::vector<std::string> v);
    static Value make_u64_list(std::vector<uint64_t> v);
    static Value make_table(std::vector<Props> v);
    static Value make_nested(const Props& v);

    bool operator==(const Value& other) const;
    bool operator!=(const Value& other) const { return !(*this == other); }
};

struct Props {
    std::vector<std::pair<std::string, Value>> entries;

    const Value* find(const std::string& key) const;
    Value* find(const std::string& key);
    bool has(const std::string& key) const { return find(key) != nullptr; }
    void set(const std::string& key, Value value);
    void set_bool(const std::string& key, bool v) { set(key, Value::make_bool(v)); }
    void set_u64(const std::string& key, uint64_t v) { set(key, Value::make_u64(v)); }
    void set_str(const std::string& key, const std::string& v) { set(key, Value::make_str(v)); }
    void set_strs(const std::string& key, std::vector<std::string> v) { set(key, Value::make_str_list(std::move(v))); }
    void set_nested(const std::string& key, const Props& v) { set(key, Value::make_nested(v)); }

    std::optional<std::string> str(const std::string& key) const;
    std::optional<uint64_t> u64(const std::string& key) const;
    std::optional<int64_t> i64(const std::string& key) const;
    std::optional<bool> bool_value(const std::string& key) const;
    std::optional<std::vector<std::string>> strs(const std::string& key) const;
    std::optional<std::vector<uint64_t>> u64s(const std::string& key) const;
    std::optional<std::vector<Props>> table(const std::string& key) const;

    bool operator==(const Props& other) const { return entries == other.entries; }
    bool operator!=(const Props& other) const { return !(*this == other); }
};

enum class NodeKind : uint8_t {
    Root = 1, Text, Button, TextField, SecureField, Toggle, Picker, List, Stack, Spacer,
    Scroll, Image, Progress, Dialog, Sheet, Toolbar, ToolbarItem, Menu, MenuItem, Navigation, Custom
};

enum class EventKind : uint8_t {
    Press = 1, Change, Submit, Focus, Select, Range, Dismiss, Action, Back, Lifecycle, EffectResult, DebugTrap
};

const char* node_kind_name(NodeKind kind);
const char* event_kind_name(EventKind kind);
std::optional<NodeKind> node_kind_from_tag(uint8_t tag);
std::optional<EventKind> event_kind_from_tag(uint8_t tag);

struct Node {
    std::string id;
    NodeKind kind = NodeKind::Root;
    Props props;
    std::vector<Node> children;
    std::vector<EventKind> events;

    const Node* find(const std::string& target) const;
    size_t node_count() const;
    bool operator==(const Node& other) const {
        return id == other.id && kind == other.kind && props == other.props && children == other.children && events == other.events;
    }
};

struct Effect {
    uint64_t request_id = 0;
    std::string kind;
    uint64_t timeout_ms = 0;
    std::string scope;
    Props payload;

    bool operator==(const Effect& other) const {
        return request_id == other.request_id && kind == other.kind && timeout_ms == other.timeout_ms &&
               scope == other.scope && payload == other.payload;
    }
};

struct Frame {
    uint8_t version = proto::kVersion;
    uint64_t sequence = 0;
    Node root;
    std::vector<Effect> effects;

    const Node* find(const std::string& id) const { return root.find(id); }
    bool operator==(const Frame& other) const {
        return version == other.version && sequence == other.sequence && root == other.root && effects == other.effects;
    }
    bool operator!=(const Frame& other) const { return !(*this == other); }
};

struct Event {
    uint8_t version = proto::kVersion;
    std::string node;
    EventKind kind = EventKind::Press;
    Props payload;

    static Event press(const std::string& node) { Event e; e.node = node; e.kind = EventKind::Press; return e; }
    static Event change(const std::string& node, Props payload) { Event e; e.node = node; e.kind = EventKind::Change; e.payload = std::move(payload); return e; }
    static Event select(const std::string& node, const std::string& key) { Event e; e.node = node; e.kind = EventKind::Select; e.payload.set_str("key", key); return e; }
    static Event submit(const std::string& node) { Event e; e.node = node; e.kind = EventKind::Submit; return e; }
    static Event focus(const std::string& node) { Event e; e.node = node; e.kind = EventKind::Focus; return e; }
    static Event action(const std::string& node, const std::string& key) { Event e; e.node = node; e.kind = EventKind::Action; e.payload.set_str("key", key); return e; }
    static Event dismiss(const std::string& node) { Event e; e.node = node; e.kind = EventKind::Dismiss; return e; }
    static Event back(const std::string& node) { Event e; e.node = node; e.kind = EventKind::Back; return e; }
    static Event range(const std::string& node, uint64_t first, uint64_t visible) {
        Event e; e.node = node; e.kind = EventKind::Range;
        e.payload.set_u64("first", first); e.payload.set_u64("visible", visible); return e;
    }
    static Event lifecycle(const std::string& name, Props extra = Props()) {
        Event e; e.node = "app"; e.kind = EventKind::Lifecycle; e.payload = std::move(extra); e.payload.set_str("name", name); return e;
    }
    static Event effect_result(uint64_t request_id, const std::string& status, const Props& result = Props()) {
        Event e; e.node = "app"; e.kind = EventKind::EffectResult;
        e.payload.set_u64("request_id", request_id);
        e.payload.set_str("status", status);
        e.payload.set_nested("result", result);
        return e;
    }
    static Event debug_trap() {
        Event e; e.node = "app"; e.kind = EventKind::DebugTrap; e.payload.set_str("trigger", "host"); return e;
    }
};

struct HostInfo {
    std::string platform = "windows";
    std::string locale = "en-US";
    std::string appearance = "light";
    uint64_t text_scale = 100;
    bool reduce_motion = false;
    bool high_contrast = false;
};

struct Manifest {
    std::string name;
    uint64_t protocol_version = 0;
    uint64_t snapshot_version = 0;
    std::vector<std::string> custom_views;
    std::vector<std::string> custom_effects;
    std::vector<std::string> builtin_effects;
};

struct DecodeError : public std::runtime_error {
    size_t offset;
    DecodeError(const std::string& message, size_t offset = 0)
        : std::runtime_error("decode error at byte " + std::to_string(offset) + ": " + message), offset(offset) {}
};

}  // namespace serum
