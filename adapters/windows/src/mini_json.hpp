#pragma once

#include "protocol.hpp"

#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace serum {

/// Minimal strict JSON value for conformance scenarios (non-negative integers).
struct JsonValue {
    enum class Type { Null, Bool, Num, Str, Arr, Obj };
    Type type = Type::Null;
    bool b = false;
    uint64_t num = 0;
    std::string str;
    std::vector<JsonValue> arr;
    std::vector<std::pair<std::string, JsonValue>> obj;

    const JsonValue* field(const std::string& key) const;
};

JsonValue parse_json(const std::string& text);
std::optional<Bytes> hex_decode(const std::string& text);
std::optional<Value> value_from_json(const JsonValue& v);
std::optional<Props> props_from_json_object(const JsonValue& obj);

}  // namespace serum
