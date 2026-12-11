#include "homekit/tlv.hpp"

namespace akicast::homekit {

Bytes tlv_encode_one(uint8_t type, const Bytes &data)
{
    Bytes result;
    if (data.size() <= 255) {
        result.push_back(type);
        result.push_back(static_cast<uint8_t>(data.size()));
        bytes_append(result, data);
        return result;
    }

    size_t left = data.size();
    size_t start = 0;
    while (left > 0) {
        const size_t chunk = left >= 255 ? 255 : left;
        result.push_back(type);
        result.push_back(static_cast<uint8_t>(chunk));
        bytes_append(result, bytes_slice(data, start, chunk));
        left -= chunk;
        start += chunk;
    }
    return result;
}

Bytes tlv_encode_one(uint8_t type, uint8_t value)
{
    return tlv_encode_one(type, Bytes{value});
}

Bytes tlv_encode(uint8_t type, const Bytes &data,
                 const std::vector<std::pair<uint8_t, Bytes>> &extra)
{
    Bytes result = tlv_encode_one(type, data);
    for (const auto &p : extra)
        bytes_append(result, tlv_encode_one(p.first, p.second));
    return result;
}

std::map<uint8_t, Bytes> tlv_decode(const Bytes &data)
{
    std::map<uint8_t, Bytes> objects;
    size_t i = 0;
    while (i + 2 <= data.size()) {
        const uint8_t type = data[i];
        const uint8_t length = data[i + 1];
        i += 2;
        if (i + length > data.size())
            break;
        Bytes chunk = bytes_slice(data, i, length);
        auto it = objects.find(type);
        if (it != objects.end())
            bytes_append(it->second, chunk);
        else
            objects.emplace(type, std::move(chunk));
        i += length;
    }
    return objects;
}

} /* namespace akicast::homekit */
