#include "homekit/util.hpp"

#include <cctype>

namespace akicast::homekit {

static int hex_nibble(char c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return -1;
}

Bytes hex_to_bytes(const std::string &hex)
{
    Bytes out;
    out.reserve(hex.size() / 2);
    for (size_t i = 0; i + 1 < hex.size(); ++i) {
        if (!std::isxdigit(static_cast<unsigned char>(hex[i])))
            continue;
        const int hi = hex_nibble(hex[i]);
        const int lo = hex_nibble(hex[i + 1]);
        if (hi < 0 || lo < 0)
            continue;
        out.push_back(static_cast<uint8_t>((hi << 4) | lo));
        ++i;
    }
    return out;
}

std::string bytes_to_hex(const Bytes &data)
{
    static const char *kHex = "0123456789abcdef";
    std::string out;
    out.resize(data.size() * 2);
    for (size_t i = 0; i < data.size(); ++i) {
        out[i * 2] = kHex[(data[i] >> 4) & 0xf];
        out[i * 2 + 1] = kHex[data[i] & 0xf];
    }
    return out;
}

Bytes maybe_hex_key(const Bytes &in, size_t expected_raw)
{
    if (in.size() == expected_raw)
        return in;
    if (in.size() == expected_raw * 2) {
        return hex_to_bytes(bytes_as_string(in));
    }
    return in;
}

} /* namespace akicast::homekit */
