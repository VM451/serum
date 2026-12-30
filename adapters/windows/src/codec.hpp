#pragma once

#include "protocol.hpp"

namespace serum {

Bytes encode_props(const Props& props);
Bytes encode_event(const Event& event);
Bytes encode_host_info(const HostInfo& host);
Props decode_props(const Bytes& bytes);
Frame decode_frame(const Bytes& bytes);
void validate_frame(const Frame& frame);
std::string json_quote(const std::string& s);
std::string json_dump(const Props& props, bool redact_value = false);
std::string json_dump(const Frame& frame);
bool is_secret_effect_kind(const std::string& kind);

}  // namespace serum
