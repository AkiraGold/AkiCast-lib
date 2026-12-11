#pragma once

#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace akicast {

using Bytes = std::vector<uint8_t>;

inline Bytes bytes_from_raw(const void *data, size_t n)
{
    const auto *p = static_cast<const uint8_t *>(data);
    return Bytes(p, p + n);
}

inline Bytes bytes_from_str(const char *s)
{
    if (!s)
        return {};
    return Bytes(reinterpret_cast<const uint8_t *>(s),
                 reinterpret_cast<const uint8_t *>(s) + std::strlen(s));
}

inline Bytes bytes_from_str(const std::string &s)
{
    return Bytes(reinterpret_cast<const uint8_t *>(s.data()),
                 reinterpret_cast<const uint8_t *>(s.data()) + s.size());
}

inline void bytes_append(Bytes &dst, const Bytes &src)
{
    dst.insert(dst.end(), src.begin(), src.end());
}

inline void bytes_append_byte(Bytes &dst, uint8_t b)
{
    dst.push_back(b);
}

inline Bytes bytes_concat(const Bytes &a, const Bytes &b)
{
    Bytes out;
    out.reserve(a.size() + b.size());
    out.insert(out.end(), a.begin(), a.end());
    out.insert(out.end(), b.begin(), b.end());
    return out;
}

inline Bytes bytes_slice(const Bytes &src, size_t offset, size_t len)
{
    if (offset >= src.size())
        return {};
    const size_t n = std::min(len, src.size() - offset);
    return Bytes(src.begin() + static_cast<std::ptrdiff_t>(offset),
                 src.begin() + static_cast<std::ptrdiff_t>(offset + n));
}

inline Bytes bytes_left(const Bytes &src, size_t n)
{
    return bytes_slice(src, 0, n);
}

inline Bytes bytes_right(const Bytes &src, size_t n)
{
    if (n >= src.size())
        return src;
    return bytes_slice(src, src.size() - n, n);
}

inline void bytes_prepend(Bytes &dst, size_t count, uint8_t value)
{
    dst.insert(dst.begin(), count, value);
}

inline std::string bytes_as_string(const Bytes &b)
{
    return std::string(reinterpret_cast<const char *>(b.data()), b.size());
}

} /* namespace akicast */
