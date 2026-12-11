#pragma once

#include "bytes.hpp"

#include <cstdint>

namespace akicast::homekit {

Bytes pack_u16_le(uint16_t value);
uint16_t unpack_u16_le(const Bytes &data);

Bytes pack_u64_le(uint64_t value);
uint64_t unpack_u64_le(const Bytes &data);

} /* namespace akicast::homekit */
