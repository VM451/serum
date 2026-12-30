#include "codec.hpp"

#include <algorithm>
#include <cstdio>
#include <set>

namespace serum {
namespace {

class Reader {
  public:
    explicit Reader(const Bytes& bytes) : bytes_(bytes) {}
    size_t pos() const { return pos_; }
    size_t remaining() const { return bytes_.size() - pos_; }

    uint8_t u8() {
        if (pos_ >= bytes_.size()) throw DecodeError("truncated", pos_);
        return bytes_[pos_++];
    }
    uint32_t u32() {
        if (remaining() < 4) throw DecodeError("truncated", pos_);
        uint32_t v = uint32_t(bytes_[pos_]) | (uint32_t(bytes_[pos_ + 1]) << 8) |
                     (uint32_t(bytes_[pos_ + 2]) << 16) | (uint32_t(bytes_[pos_ + 3]) << 24);
        pos_ += 4;
        return v;
    }
    uint64_t u64() {
        if (remaining() < 8) throw DecodeError("truncated", pos_);
        uint64_t v = 0;
        for (int i = 0; i < 8; ++i) v |= uint64_t(bytes_[pos_ + i]) << (8 * i);
        pos_ += 8;
        return v;
    }
    Bytes raw(size_t n) {
        if (n > remaining()) throw DecodeError("truncated", pos_);
        Bytes out(bytes_.begin() + pos_, bytes_.begin() + pos_ + n);
        pos_ += n;
        return out;
    }
    std::string str() {
        size_t at = pos_;
        uint32_t n = u32();
        if (n > remaining()) throw DecodeError("truncated", at);
        std::string s(reinterpret_cast<const char*>(bytes_.data() + pos_), n);
        pos_ += n;
        // Validate UTF-8 (reject lone continuation bytes, overlongs, surrogates, > U+10FFFF).
        if (!valid_utf8(s)) throw DecodeError("invalid UTF-8 string", at);
        return s;
    }
    bool boolean() {
        size_t at = pos_;
        uint8_t b = u8();
        if (b == 0) return false;
        if (b == 1) return true;
        throw DecodeError("boolean byte is not 0 or 1", at);
    }

  private:
    static bool valid_utf8(const std::string& s) {
        size_t i = 0;
        const size_t n = s.size();
        while (i < n) {
            unsigned char c = static_cast<unsigned char>(s[i]);
            if (c < 0x80) { ++i; continue; }
            int extra = 0;
            uint32_t cp = 0;
            if ((c & 0xE0) == 0xC0) { extra = 1; cp = c & 0x1F; }
            else if ((c & 0xF0) == 0xE0) { extra = 2; cp = c & 0x0F; }
            else if ((c & 0xF8) == 0xF0) { extra = 3; cp = c & 0x07; }
            else return false;
            if (i + extra >= n) return false;
            for (int k = 1; k <= extra; ++k) {
                unsigned char cc = static_cast<unsigned char>(s[i + k]);
                if ((cc & 0xC0) != 0x80) return false;
                cp = (cp << 6) | (cc & 0x3F);
            }
            if (extra == 1 && cp < 0x80) return false;
            if (extra == 2 && cp < 0x800) return false;
            if (extra == 3 && cp < 0x10000) return false;
            if (cp > 0x10FFFF) return false;
            if (cp >= 0xD800 && cp <= 0xDFFF) return false;
            i += extra + 1;
        }
        return true;
    }

    const Bytes& bytes_;
    size_t pos_ = 0;
};

void put_u32(Bytes& out, uint32_t v) {
    out.push_back(uint8_t(v & 0xFF));
    out.push_back(uint8_t((v >> 8) & 0xFF));
    out.push_back(uint8_t((v >> 16) & 0xFF));
    out.push_back(uint8_t((v >> 24) & 0xFF));
}

void put_u64(Bytes& out, uint64_t v) {
    for (int i = 0; i < 8; ++i) out.push_back(uint8_t((v >> (8 * i)) & 0xFF));
}

void put_str(Bytes& out, const std::string& s) {
    put_u32(out, uint32_t(s.size()));
    out.insert(out.end(), s.begin(), s.end());
}

void put_value(Bytes& out, const Value& v);

void put_props_impl(Bytes& out, const Props& props) {
    put_u32(out, uint32_t(props.entries.size()));
    for (const auto& e : props.entries) {
        put_str(out, e.first);
        put_value(out, e.second);
    }
}

void put_value(Bytes& out, const Value& v) {
    switch (v.kind) {
        case Value::Kind::Bool:
            out.push_back(1);
            out.push_back(v.b ? 1 : 0);
            break;
        case Value::Kind::U64:
            out.push_back(2);
            put_u64(out, v.u);
            break;
        case Value::Kind::I64:
            out.push_back(3);
            put_u64(out, static_cast<uint64_t>(v.i));
            break;
        case Value::Kind::Str:
            out.push_back(4);
            put_str(out, v.s);
            break;
        case Value::Kind::Bytes:
            out.push_back(5);
            put_u32(out, uint32_t(v.bytes.size()));
            out.insert(out.end(), v.bytes.begin(), v.bytes.end());
            break;
        case Value::Kind::StrList:
            out.push_back(6);
            put_u32(out, uint32_t(v.strs.size()));
            for (const auto& s : v.strs) put_str(out, s);
            break;
        case Value::Kind::U64List:
            out.push_back(7);
            put_u32(out, uint32_t(v.u64s.size()));
            for (uint64_t n : v.u64s) put_u64(out, n);
            break;
        case Value::Kind::Table:
            out.push_back(8);
            put_u32(out, uint32_t(v.table.size()));
            for (const auto& row : v.table) put_props_impl(out, row);
            break;
        case Value::Kind::Nested: {
            out.push_back(9);
            static const Props empty;
            put_props_impl(out, v.nested ? *v.nested : empty);
            break;
        }
    }
}

Props read_props(Reader& r, int depth);

Value read_value(Reader& r, int depth) {
    size_t at = r.pos();
    uint8_t tag = r.u8();
    switch (tag) {
        case 1: return Value::make_bool(r.boolean());
        case 2: return Value::make_u64(r.u64());
        case 3: return Value::make_i64(static_cast<int64_t>(r.u64()));
        case 4: return Value::make_str(r.str());
        case 5: {
            uint32_t n = r.u32();
            return Value::make_bytes(r.raw(n));
        }
        case 6: {
            uint32_t count = r.u32();
            if (count > r.remaining()) throw DecodeError("string list count exceeds input", r.pos());
            std::vector<std::string> xs;
            xs.reserve(std::min<uint32_t>(count, 4096));
            for (uint32_t i = 0; i < count; ++i) xs.push_back(r.str());
            return Value::make_str_list(std::move(xs));
        }
        case 7: {
            uint32_t count = r.u32();
            if (count > r.remaining() / 8) throw DecodeError("u64 list count exceeds input", r.pos());
            std::vector<uint64_t> xs;
            xs.reserve(std::min<uint32_t>(count, 4096));
            for (uint32_t i = 0; i < count; ++i) xs.push_back(r.u64());
            return Value::make_u64_list(std::move(xs));
        }
        case 8: {
            if (depth + 1 > proto::kMaxPropsDepth) throw DecodeError("props depth exceeded", at);
            uint32_t count = r.u32();
            if (count > r.remaining()) throw DecodeError("table count exceeds input", r.pos());
            std::vector<Props> rows;
            rows.reserve(std::min<uint32_t>(count, 4096));
            for (uint32_t i = 0; i < count; ++i) rows.push_back(read_props(r, depth + 1));
            return Value::make_table(std::move(rows));
        }
        case 9:
            return Value::make_nested(read_props(r, depth + 1));
        default:
            throw DecodeError("unknown property value tag " + std::to_string(tag), at);
    }
}

Props read_props(Reader& r, int depth) {
    if (depth > proto::kMaxPropsDepth) throw DecodeError("props depth exceeded", r.pos());
    uint32_t count = r.u32();
    if (count > r.remaining()) throw DecodeError("props count exceeds input", r.pos());
    Props props;
    for (uint32_t i = 0; i < count; ++i) {
        std::string key = r.str();
        Value value = read_value(r, depth);
        // Core Props are an ordered list; lookup returns the first entry.
        if (!props.has(key)) props.entries.emplace_back(std::move(key), std::move(value));
    }
    return props;
}

Node read_node(Reader& r, int depth) {
    if (depth > proto::kMaxNodeDepth) throw DecodeError("node depth exceeded", r.pos());
    Node node;
    size_t id_at = r.pos();
    node.id = r.str();
    if (node.id.size() > 128) throw DecodeError("node id is too long", id_at);
    size_t tag_at = r.pos();
    uint8_t tag = r.u8();
    auto kind = node_kind_from_tag(tag);
    if (!kind) throw DecodeError("unknown node kind tag " + std::to_string(tag), tag_at);
    node.kind = *kind;
    node.props = read_props(r, 0);
    uint32_t child_count = r.u32();
    if (child_count > r.remaining()) throw DecodeError("child count exceeds input", r.pos());
    node.children.reserve(std::min<uint32_t>(child_count, 256));
    for (uint32_t i = 0; i < child_count; ++i) node.children.push_back(read_node(r, depth + 1));
    uint8_t event_count = r.u8();
    if (event_count > r.remaining()) throw DecodeError("event count exceeds input", r.pos());
    for (uint8_t i = 0; i < event_count; ++i) {
        size_t eat = r.pos();
        uint8_t etag = r.u8();
        auto ev = event_kind_from_tag(etag);
        if (!ev) throw DecodeError("unknown event tag " + std::to_string(etag), eat);
        node.events.push_back(*ev);
    }
    return node;
}

bool is_token(const std::string& s) {
    if (s.empty() || s.size() > 128) return false;
    for (unsigned char c : s) {
        bool ok = (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '.' || c == '_' || c == '-';
        if (!ok) return false;
    }
    return true;
}

bool is_name(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n");
    return a != std::string::npos;
}

std::string require_str(const Props& p, const std::string& key, bool allow_empty = true) {
    auto v = p.str(key);
    if (!v) throw DecodeError("property '" + key + "' must be a string");
    if (!allow_empty && v->empty()) throw DecodeError("property '" + key + "' must not be empty");
    return *v;
}

void require_name(const Props& p, const std::string& key) {
    if (!is_name(require_str(p, key, false))) throw DecodeError("accessible name '" + key + "' is blank");
}

uint64_t require_u64(const Props& p, const std::string& key) {
    auto v = p.u64(key);
    if (!v) throw DecodeError("property '" + key + "' must be a u64");
    return *v;
}

bool require_bool(const Props& p, const std::string& key) {
    auto v = p.bool_value(key);
    if (!v) throw DecodeError("property '" + key + "' must be a bool");
    return *v;
}

// Choice props are optional: when present they must be a string in the set.
void require_choice(const Props& p, const std::string& key, std::initializer_list<const char*> choices) {
    if (!p.has(key)) return;
    std::string s = require_str(p, key);
    for (const char* c : choices) {
        if (s == c) return;
    }
    throw DecodeError("property '" + key + "' has invalid value '" + s + "'");
}

const std::set<std::string>& raw_style_keys() {
    static const std::set<std::string> keys = {"color", "colour", "background", "foreground", "font", "font_size", "font_family", "tint", "accent"};
    return keys;
}

void check_keyed_rows(const std::vector<Props>& rows, const std::string& at) {
    std::set<std::string> keys;
    for (const auto& row : rows) {
        std::string key = require_str(row, "key", false);
        if (!keys.insert(key).second) throw DecodeError(at + ": duplicate key '" + key + "'");
        require_name(row, "label");
    }
}

std::vector<EventKind> expected_events(NodeKind kind) {
    switch (kind) {
        case NodeKind::Button: case NodeKind::ToolbarItem: case NodeKind::MenuItem: return {EventKind::Press};
        case NodeKind::TextField: return {EventKind::Change, EventKind::Submit, EventKind::Focus};
        case NodeKind::SecureField: return {EventKind::Change, EventKind::Submit};
        case NodeKind::Toggle: return {EventKind::Change};
        case NodeKind::Picker: return {EventKind::Select};
        case NodeKind::List: return {EventKind::Select, EventKind::Range};
        case NodeKind::Dialog: return {EventKind::Dismiss, EventKind::Action};
        case NodeKind::Sheet: return {EventKind::Dismiss};
        case NodeKind::Navigation: return {EventKind::Back, EventKind::Select};
        default: return {};
    }
}

void validate_node_shape(const Node& node) {
    const Props& p = node.props;
    for (const auto& e : p.entries) {
        if (raw_style_keys().count(e.first)) throw DecodeError("raw style property '" + e.first + "' is not allowed");
    }
    auto want = expected_events(node.kind);
    std::set<EventKind> want_set(want.begin(), want.end());
    std::set<EventKind> seen;
    for (EventKind e : node.events) {
        if (!want_set.count(e)) throw DecodeError(std::string("node '") + node.id + "' declares an event its type cannot emit");
        if (!seen.insert(e).second) throw DecodeError("node '" + node.id + "' declares a duplicate event");
    }
    if (seen != want_set) throw DecodeError("node '" + node.id + "' is missing declared events");

    switch (node.kind) {
        case NodeKind::Root:
            require_name(p, "title");
            require_choice(p, "appearance", {"light", "dark"});
            if (p.has("locale") && require_str(p, "locale").empty()) throw DecodeError("locale must not be empty");
            break;
        case NodeKind::Text:
            (void)require_str(p, "text");
            require_choice(p, "style", {"title", "subtitle", "headline", "body", "caption", "mono"});
            break;
        case NodeKind::Button:
            require_name(p, "label");
            require_choice(p, "role", {"normal", "primary", "destructive"});
            require_choice(p, "emphasis", {"normal", "quiet"});
            break;
        case NodeKind::TextField:
            require_name(p, "label");
            (void)require_str(p, "text");
            (void)require_u64(p, "revision");
            break;
        case NodeKind::SecureField:
            if (p.has("text")) throw DecodeError("secret value must not appear in a frame");
            require_name(p, "label");
            (void)require_u64(p, "revision");
            break;
        case NodeKind::Toggle:
            require_name(p, "label");
            (void)require_bool(p, "checked");
            break;
        case NodeKind::Picker: {
            require_name(p, "label");
            auto options = p.table("options");
            if (!options || options->empty()) throw DecodeError("picker options missing");
            check_keyed_rows(*options, "picker '" + node.id + "' options");
            std::string selected = require_str(p, "selected");
            if (!selected.empty()) {
                bool found = false;
                for (const auto& o : *options) if (o.str("key") == selected) found = true;
                if (!found) throw DecodeError("picker '" + node.id + "' selected key is not an option");
            }
            break;
        }
        case NodeKind::List: {
            require_name(p, "label");
            uint64_t count = require_u64(p, "count");
            uint64_t first = require_u64(p, "first");
            auto rows = p.table("rows");
            if (!rows) throw DecodeError("list rows must be a table");
            (void)require_str(p, "selected");
            if (first > count || uint64_t(rows->size()) > count - first) throw DecodeError("list window is outside the list");
            if (count > proto::kListVirtualizeThreshold) {
                if (rows->size() > 200) throw DecodeError("list window too large");
            } else {
                if (first != 0 || uint64_t(rows->size()) != count) throw DecodeError("small list must carry every row from index 0");
            }
            check_keyed_rows(*rows, "list '" + node.id + "' rows");
            break;
        }
        case NodeKind::Stack: {
            std::string dir = require_str(p, "direction");
            if (dir != "vertical" && dir != "horizontal") throw DecodeError("stack direction invalid");
            if (auto step = p.u64("spacing"); step && *step > 6) throw DecodeError("stack spacing step must be 0...6");
            break;
        }
        case NodeKind::Spacer:
            break;
        case NodeKind::Scroll:
            require_choice(p, "axis", {"vertical", "horizontal", "both"});
            break;
        case NodeKind::Image:
            (void)require_str(p, "asset", false);
            require_name(p, "alt");
            require_choice(p, "size", {"small", "medium", "large", "fill"});
            break;
        case NodeKind::Progress: {
            require_name(p, "label");
            bool indet = p.bool_value("indeterminate").value_or(false);
            if (indet) {
                if (p.has("value")) throw DecodeError("indeterminate progress must not carry a value");
            } else if (require_u64(p, "value") > 100) {
                throw DecodeError("progress value must be 0...100");
            }
            break;
        }
        case NodeKind::Dialog: {
            require_name(p, "title");
            (void)require_str(p, "message");
            auto actions = p.table("actions");
            if (!actions || actions->empty()) throw DecodeError("dialog actions missing");
            check_keyed_rows(*actions, "dialog actions");
            for (const auto& a : *actions) require_choice(a, "role", {"normal", "primary", "destructive"});
            require_choice(p, "kind", {"alert", "confirm", "info"});
            break;
        }
        case NodeKind::Sheet:
            require_name(p, "title");
            break;
        case NodeKind::Toolbar:
            for (const auto& c : node.children) if (c.kind != NodeKind::ToolbarItem) throw DecodeError("toolbar children must be toolbar items");
            break;
        case NodeKind::ToolbarItem:
        case NodeKind::MenuItem:
            require_name(p, "label");
            require_choice(p, "role", {"normal", "primary", "destructive"});
            break;
        case NodeKind::Menu:
            for (const auto& c : node.children) if (c.kind != NodeKind::MenuItem) throw DecodeError("menu children must be menu items");
            break;
        case NodeKind::Navigation: {
            auto items = p.table("items");
            if (!items || items->empty()) throw DecodeError("navigation items missing");
            check_keyed_rows(*items, "navigation items");
            auto path = p.strs("path");
            if (!path || path->empty()) throw DecodeError("navigation path missing");
            bool first_ok = false;
            for (const auto& item : *items) if (item.str("key") == path->front()) first_ok = true;
            if (!first_ok) throw DecodeError("navigation path does not start at an item");
            for (const auto& k : *path) if (k.empty()) throw DecodeError("navigation path contains an empty key");
            break;
        }
        case NodeKind::Custom: {
            std::string name = require_str(p, "name", false);
            if (!is_token(name)) throw DecodeError("custom view name '" + name + "' is invalid");
            require_name(p, "label");
            break;
        }
    }

    switch (node.kind) {
        case NodeKind::Scroll:
        case NodeKind::Navigation:
            if (node.children.size() != 1) throw DecodeError(std::string(node_kind_name(node.kind)) + " must have exactly one child");
            break;
        case NodeKind::Root: case NodeKind::Stack: case NodeKind::Sheet: case NodeKind::Toolbar: case NodeKind::Menu:
            break;
        default:
            if (!node.children.empty()) throw DecodeError("node '" + node.id + "' must not have children");
    }
}

void validate_effect(const Effect& e) {
    if (!is_token(e.kind)) throw DecodeError("invalid effect kind '" + e.kind + "'");
    if (e.request_id == 0) throw DecodeError("effect request_id must not be 0");
    if (e.timeout_ms < proto::kMinEffectTimeoutMs || e.timeout_ms > proto::kMaxEffectTimeoutMs) throw DecodeError("effect timeout out of range");
    if (e.scope.empty() || e.scope.size() > 128) throw DecodeError("effect scope invalid");
    const Props& p = e.payload;
    if (e.kind == proto::kEffectHTTPRequest) {
        std::string method = require_str(p, "method");
        if (method != "GET" && method != "POST" && method != "PUT" && method != "PATCH" && method != "DELETE") throw DecodeError("http method invalid");
        std::string url = require_str(p, "url", false);
        if (url.rfind("https://", 0) != 0 || url.size() > 2048) throw DecodeError("http url must be https");
    } else if (e.kind == proto::kEffectStorageGet || e.kind == proto::kEffectStorageRemove ||
               e.kind == proto::kEffectSecretGet || e.kind == proto::kEffectSecretDelete) {
        (void)require_str(p, "key", false);
    } else if (e.kind == proto::kEffectStorageSet || e.kind == proto::kEffectSecretSet) {
        (void)require_str(p, "key", false);
        (void)require_str(p, "value");
    }
}

}  // namespace

bool is_secret_effect_kind(const std::string& kind) {
    return kind == proto::kEffectSecretGet || kind == proto::kEffectSecretSet || kind == proto::kEffectSecretDelete;
}

Bytes encode_props(const Props& props) {
    Bytes out;
    put_props_impl(out, props);
    return out;
}

Bytes encode_event(const Event& event) {
    // Deterministic: keys sorted so the same event always yields the same bytes.
    Props sorted;
    std::vector<const std::pair<std::string, Value>*> ptrs;
    ptrs.reserve(event.payload.entries.size());
    for (const auto& e : event.payload.entries) ptrs.push_back(&e);
    std::sort(ptrs.begin(), ptrs.end(), [](const auto* a, const auto* b) { return a->first < b->first; });
    for (const auto* e : ptrs) sorted.entries.push_back(*e);
    Bytes out;
    out.push_back(event.version);
    put_str(out, event.node);
    out.push_back(static_cast<uint8_t>(event.kind));
    put_props_impl(out, sorted);
    return out;
}

Bytes encode_host_info(const HostInfo& host) {
    Props p;
    p.set_str("platform", host.platform);
    p.set_str("locale", host.locale);
    p.set_str("appearance", host.appearance);
    p.set_u64("text_scale", host.text_scale);
    p.set_bool("reduce_motion", host.reduce_motion);
    p.set_bool("high_contrast", host.high_contrast);
    return encode_props(p);
}

Props decode_props(const Bytes& bytes) {
    Reader r(bytes);
    Props p = read_props(r, 0);
    if (r.remaining() != 0) throw DecodeError("trailing bytes after props", r.pos());
    return p;
}

void validate_frame(const Frame& frame) {
    if (frame.version != proto::kVersion) throw DecodeError("bad frame version");
    if (frame.root.kind != NodeKind::Root) throw DecodeError("frame root is not a root node");
    std::set<std::string> seen;
    size_t nodes = 0;
    size_t modals = 0;
    struct Walker {
        std::set<std::string>& seen;
        size_t& nodes;
        size_t& modals;
        void walk(const Node& n, int depth) {
            if (depth > proto::kMaxNodeDepth) throw DecodeError("node depth exceeded");
            if (n.id.empty()) throw DecodeError("node id is empty");
            if (!seen.insert(n.id).second) throw DecodeError("duplicate node id '" + n.id + "'");
            if (++nodes > proto::kMaxFrameNodes) throw DecodeError("too many nodes");
            if (n.kind == NodeKind::Dialog || n.kind == NodeKind::Sheet) {
                if (++modals > 1) throw DecodeError("only one modal is allowed at a time");
            }
            validate_node_shape(n);
            for (const auto& c : n.children) walk(c, depth + 1);
        }
    };
    Walker w{seen, nodes, modals};
    w.walk(frame.root, 0);
    std::set<uint64_t> req_ids;
    for (const auto& e : frame.effects) {
        validate_effect(e);
        if (!req_ids.insert(e.request_id).second) throw DecodeError("duplicate effect request_id " + std::to_string(e.request_id));
    }
}

Frame decode_frame(const Bytes& bytes) {
    Reader r(bytes);
    size_t ver_at = r.pos();
    uint8_t version = r.u8();
    if (version != proto::kVersion) throw DecodeError("unsupported frame version " + std::to_string(version), ver_at);
    Frame frame;
    frame.version = version;
    frame.sequence = r.u64();
    frame.root = read_node(r, 0);
    uint32_t effect_count = r.u32();
    if (effect_count > r.remaining()) throw DecodeError("effect count exceeds input", r.pos());
    frame.effects.reserve(std::min<uint32_t>(effect_count, 256));
    for (uint32_t i = 0; i < effect_count; ++i) {
        Effect e;
        e.request_id = r.u64();
        e.kind = r.str();
        e.timeout_ms = r.u32();
        e.scope = r.str();
        e.payload = read_props(r, 0);
        frame.effects.push_back(std::move(e));
    }
    if (r.remaining() != 0) throw DecodeError("trailing bytes after frame", r.pos());
    validate_frame(frame);
    return frame;
}

std::string json_quote(const std::string& s) {
    std::string out = "\"";
    for (unsigned char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", c);
                    out += buf;
                } else {
                    out.push_back(static_cast<char>(c));
                }
        }
    }
    out += "\"";
    return out;
}

static std::string json_dump_value(const Value& v) {
    switch (v.kind) {
        case Value::Kind::Bool: return v.b ? "true" : "false";
        case Value::Kind::U64: return std::to_string(v.u);
        case Value::Kind::I64: return std::to_string(v.i);
        case Value::Kind::Str: return json_quote(v.s);
        case Value::Kind::Bytes: {
            static const char* hex = "0123456789abcdef";
            std::string out = "\"hex:";
            for (uint8_t b : v.bytes) { out.push_back(hex[b >> 4]); out.push_back(hex[b & 15]); }
            out += "\"";
            return out;
        }
        case Value::Kind::StrList: {
            std::string out = "[";
            for (size_t i = 0; i < v.strs.size(); ++i) {
                if (i) out += ",";
                out += json_quote(v.strs[i]);
            }
            return out + "]";
        }
        case Value::Kind::U64List: {
            std::string out = "[";
            for (size_t i = 0; i < v.u64s.size(); ++i) {
                if (i) out += ",";
                out += std::to_string(v.u64s[i]);
            }
            return out + "]";
        }
        case Value::Kind::Table: {
            std::string out = "[";
            for (size_t i = 0; i < v.table.size(); ++i) {
                if (i) out += ",";
                out += json_dump(v.table[i], false);
            }
            return out + "]";
        }
        case Value::Kind::Nested: {
            static const Props empty;
            return json_dump(v.nested ? *v.nested : empty, false);
        }
    }
    return "null";
}

std::string json_dump(const Props& props, bool redact_value) {
    std::vector<const std::pair<std::string, Value>*> ptrs;
    ptrs.reserve(props.entries.size());
    for (const auto& e : props.entries) ptrs.push_back(&e);
    std::sort(ptrs.begin(), ptrs.end(), [](const auto* a, const auto* b) { return a->first < b->first; });
    std::string out = "{";
    for (size_t i = 0; i < ptrs.size(); ++i) {
        if (i) out += ",";
        out += json_quote(ptrs[i]->first) + ":";
        if (redact_value && ptrs[i]->first == "value") {
            out += json_quote("<redacted>");
        } else {
            out += json_dump_value(ptrs[i]->second);
        }
    }
    return out + "}";
}

static std::string json_dump_node(const Node& n) {
    std::string out = "{\"id\":" + json_quote(n.id) + ",\"kind\":" + json_quote(node_kind_name(n.kind)) +
                      ",\"props\":" + json_dump(n.props, false) + ",\"children\":[";
    for (size_t i = 0; i < n.children.size(); ++i) {
        if (i) out += ",";
        out += json_dump_node(n.children[i]);
    }
    out += "],\"events\":[";
    for (size_t i = 0; i < n.events.size(); ++i) {
        if (i) out += ",";
        out += json_quote(event_kind_name(n.events[i]));
    }
    return out + "]}";
}

std::string json_dump(const Frame& frame) {
    std::string out = "{\"version\":" + std::to_string(frame.version) + ",\"sequence\":" + std::to_string(frame.sequence) +
                      ",\"root\":" + json_dump_node(frame.root) + ",\"effects\":[";
    for (size_t i = 0; i < frame.effects.size(); ++i) {
        if (i) out += ",";
        const Effect& e = frame.effects[i];
        out += "{\"request_id\":" + std::to_string(e.request_id) + ",\"kind\":" + json_quote(e.kind) +
               ",\"timeout_ms\":" + std::to_string(e.timeout_ms) + ",\"scope\":" + json_quote(e.scope) +
               ",\"payload\":" + json_dump(e.payload, is_secret_effect_kind(e.kind)) + "}";
    }
    return out + "]}";
}

}  // namespace serum
