#pragma once

#include "bytes.hpp"

#include <string>

namespace akicast::homekit {

Bytes hex_to_bytes(const std::string &hex);
std::string bytes_to_hex(const Bytes &data);

/** If input looks like 64-char hex, decode; otherwise treat as raw bytes. */
Bytes maybe_hex_key(const Bytes &in, size_t expected_raw = 32);

} /* namespace akicast::homekit */
