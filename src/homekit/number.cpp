#include "homekit/number.hpp"

namespace akicast::homekit {

Bytes pack_u16_le(uint16_t value)
{
    return Bytes{static_cast<uint8_t>(value & 0xff),
                 static_cast<uint8_t>((value >> 8) & 0xff)};
}

uint16_t unpack_u16_le(const Bytes &data)
{
    if (data.size() < 2)
        return 0;
    return static_cast<uint16_t>(data[0] | (static_cast<uint16_t>(data[1]) << 8));
}

Bytes pack_u64_le(uint64_t value)
{
    Bytes out(8, 0);
    for (int i = 0; i < 8; ++i)
        out[static_cast<size_t>(i)] = static_cast<uint8_t>((value >> (8 * i)) & 0xff);
    return out;
}

uint64_t unpack_u64_le(const Bytes &data)
{
    if (data.size() < 8)
        return 0;
    uint64_t v = 0;
    for (int i = 0; i < 8; ++i)
        v |= static_cast<uint64_t>(data[static_cast<size_t>(i)]) << (8 * i);
    return v;
}

} /* namespace akicast::homekit */
