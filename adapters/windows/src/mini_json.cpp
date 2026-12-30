#include "mini_json.hpp"

#include <cstdlib>
#include <stdexcept>

namespace serum {
namespace {

struct Parser {
    const std::string& src;
    size_t pos = 0;

    explicit Parser(const std::string& s) : src(s) {}

    [[noreturn]] void fail(const std::string& what) const {
        throw std::runtime_error("JSON error at byte " + std::to_string(pos) + ": " + what);
    }

    void skip_ws() {
        while (pos < src.size()) {
            char c = src[pos];
            if (c == ' ' || c == '\n' || c == '\r' || c == '\t') ++pos;
            else break;
        }
    }

    static int hex_val(char c) {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    }

    static void push_utf8(std::string& out, uint32_t cp) {
        if (cp < 0x80) {
            out.push_back(static_cast<char>(cp));
        } else if (cp < 0x800) {
            out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
            out.push_back(static_cast<char>(0x80 | (cp & 63)));
        } else if (cp < 0x10000) {
            out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 63)));
            out.push_back(static_cast<char>(0x80 | (cp & 63)));
        } else {
            out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 63)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 63)));
            out.push_back(static_cast<char>(0x80 | (cp & 63)));
        }
    }

    uint32_t read_hex4() {
        if (pos + 4 > src.size()) fail("truncated \\u escape");
        uint32_t acc = 0;
        for (int i = 0; i < 4; ++i) {
            int d = hex_val(src[pos++]);
            if (d < 0) fail("bad hex digit in \\u escape");
            acc = acc * 16 + uint32_t(d);
        }
        return acc;
    }

    std::string parse_string() {
        if (pos >= src.size() || src[pos] != '"') fail("expected string");
        ++pos;
        std::string out;
        while (true) {
            if (pos >= src.size()) fail("unterminated string");
            char c = src[pos++];
            if (c == '"') return out;
            if (c == '\\') {
                if (pos >= src.size()) fail("unterminated escape");
                char e = src[pos++];
                switch (e) {
                    case '"': out.push_back('"'); break;
                    case '\\': out.push_back('\\'); break;
                    case '/': out.push_back('/'); break;
                    case 'b': out.push_back('\b'); break;
                    case 'f': out.push_back('\f'); break;
                    case 'n': out.push_back('\n'); break;
                    case 'r': out.push_back('\r'); break;
                    case 't': out.push_back('\t'); break;
                    case 'u': {
                        uint32_t hi = read_hex4();
                        if (hi >= 0xD800 && hi <= 0xDBFF) {
                            if (pos + 2 <= src.size() && src[pos] == '\\' && src[pos + 1] == 'u') {
                                pos += 2;
                                uint32_t lo = read_hex4();
                                if (lo >= 0xDC00 && lo <= 0xDFFF) {
                                    push_utf8(out, 0x10000 + ((hi - 0xD800) << 10) + (lo - 0xDC00));
                                    break;
                                }
                            }
                            fail("bad surrogate pair");
                        }
                        push_utf8(out, hi);
                        break;
                    }
                    default: fail("unknown escape");
                }
            } else {
                out.push_back(c);
            }
        }
    }

    JsonValue parse_value() {
        skip_ws();
        if (pos >= src.size()) fail("unexpected end");
        char c = src[pos];
        if (c == '{') return parse_object();
        if (c == '[') return parse_array();
        if (c == '"') {
            JsonValue v;
            v.type = JsonValue::Type::Str;
            v.str = parse_string();
            return v;
        }
        if (c == 't') {
            expect_lit("true");
            JsonValue v;
            v.type = JsonValue::Type::Bool;
            v.b = true;
            return v;
        }
        if (c == 'f') {
            expect_lit("false");
            JsonValue v;
            v.type = JsonValue::Type::Bool;
            v.b = false;
            return v;
        }
        if (c == 'n') {
            expect_lit("null");
            return JsonValue{};
        }
        if (c >= '0' && c <= '9') {
            uint64_t acc = 0;
            size_t digits = 0;
            while (pos < src.size() && src[pos] >= '0' && src[pos] <= '9') {
                acc = acc * 10 + uint64_t(src[pos] - '0');
                ++pos;
                ++digits;
            }
            if (digits == 0) fail("bad number");
            if (pos < src.size() && (src[pos] == '.' || src[pos] == 'e' || src[pos] == 'E')) fail("only integer numbers are supported");
            JsonValue v;
            v.type = JsonValue::Type::Num;
            v.num = acc;
            return v;
        }
        fail("unexpected character");
    }

    void expect_lit(const char* lit) {
        size_t n = std::char_traits<char>::length(lit);
        if (src.compare(pos, n, lit) != 0) fail("bad literal");
        pos += n;
    }

    JsonValue parse_array() {
        ++pos;
        JsonValue v;
        v.type = JsonValue::Type::Arr;
        skip_ws();
        if (pos < src.size() && src[pos] == ']') { ++pos; return v; }
        while (true) {
            v.arr.push_back(parse_value());
            skip_ws();
            if (pos >= src.size()) fail("unterminated array");
            char c = src[pos++];
            if (c == ',') continue;
            if (c == ']') return v;
            fail("expected ',' or ']'");
        }
    }

    JsonValue parse_object() {
        ++pos;
        JsonValue v;
        v.type = JsonValue::Type::Obj;
        skip_ws();
        if (pos < src.size() && src[pos] == '}') { ++pos; return v; }
        while (true) {
            skip_ws();
            std::string key = parse_string();
            skip_ws();
            if (pos >= src.size() || src[pos] != ':') fail("expected ':'");
            ++pos;
            v.obj.emplace_back(std::move(key), parse_value());
            skip_ws();
            if (pos >= src.size()) fail("unterminated object");
            char c = src[pos++];
            if (c == ',') continue;
            if (c == '}') return v;
            fail("expected ',' or '}'");
        }
    }
};

}  // namespace

const JsonValue* JsonValue::field(const std::string& key) const {
    if (type != Type::Obj) return nullptr;
    for (const auto& kv : obj) {
        if (kv.first == key) return &kv.second;
    }
    return nullptr;
}

JsonValue parse_json(const std::string& text) {
    Parser p(text);
    JsonValue v = p.parse_value();
    p.skip_ws();
    if (p.pos != text.size()) p.fail("trailing characters");
    return v;
}

std::optional<Bytes> hex_decode(const std::string& text) {
    auto val = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    };
    if (text.size() % 2 != 0) return std::nullopt;
    Bytes out;
    out.reserve(text.size() / 2);
    for (size_t i = 0; i < text.size(); i += 2) {
        int hi = val(text[i]);
        int lo = val(text[i + 1]);
        if (hi < 0 || lo < 0) return std::nullopt;
        out.push_back(static_cast<uint8_t>(hi * 16 + lo));
    }
    return out;
}

std::optional<Value> value_from_json(const JsonValue& v) {
    switch (v.type) {
        case JsonValue::Type::Null: return std::nullopt;
        case JsonValue::Type::Bool: return Value::make_bool(v.b);
        case JsonValue::Type::Num: return Value::make_u64(v.num);
        case JsonValue::Type::Str: return Value::make_str(v.str);
        case JsonValue::Type::Arr: {
            bool all_str = true, all_num = true;
            for (const auto& item : v.arr) {
                if (item.type != JsonValue::Type::Str) all_str = false;
                if (item.type != JsonValue::Type::Num) all_num = false;
            }
            if (all_str) {
                std::vector<std::string> xs;
                for (const auto& item : v.arr) xs.push_back(item.str);
                return Value::make_str_list(std::move(xs));
            }
            if (all_num) {
                std::vector<uint64_t> xs;
                for (const auto& item : v.arr) xs.push_back(item.num);
                return Value::make_u64_list(std::move(xs));
            }
            return std::nullopt;
        }
        case JsonValue::Type::Obj: {
            auto props = props_from_json_object(v);
            if (!props) return std::nullopt;
            return Value::make_nested(*props);
        }
    }
    return std::nullopt;
}

std::optional<Props> props_from_json_object(const JsonValue& obj) {
    if (obj.type != JsonValue::Type::Obj) return std::nullopt;
    Props props;
    for (const auto& kv : obj.obj) {
        auto value = value_from_json(kv.second);
        if (!value) return std::nullopt;
        props.entries.emplace_back(kv.first, std::move(*value));
    }
    return props;
}

}  // namespace serum
