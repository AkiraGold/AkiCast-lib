#include "homekit/credentials.hpp"

#include "homekit/encryption.hpp"
#include "homekit/number.hpp"
#include "homekit/util.hpp"

#include <algorithm>
#include <sstream>

namespace akicast::homekit {

Credentials::Credentials(std::string unique_identifier, Bytes identifier, std::string pairing_id,
                         Bytes public_key, Bytes encryption_key)
    : unique_identifier_(std::move(unique_identifier))
    , identifier_(std::move(identifier))
    , pairing_id_(std::move(pairing_id))
    , public_key_(std::move(public_key))
    , encryption_key_(std::move(encryption_key))
    , write_key_(encryption_key_)
    , read_key_(encryption_key_)
{
}

Credentials Credentials::parse(const std::string &text)
{
    std::vector<std::string> parts;
    std::string cur;
    for (char c : text) {
        if (c == ':') {
            parts.push_back(cur);
            cur.clear();
        } else {
            cur.push_back(c);
        }
    }
    parts.push_back(cur);
    if (parts.size() != 5)
        return Credentials({}, {}, {}, {}, {});

    Bytes identifier = hex_to_bytes(parts[1]);
    std::string pairing_id = bytes_as_string(hex_to_bytes(parts[2]));
    Bytes public_key = hex_to_bytes(parts[3]);
    Bytes encryption_key = hex_to_bytes(parts[4]);
    return Credentials(parts[0], std::move(identifier), std::move(pairing_id), std::move(public_key),
                       std::move(encryption_key));
}

std::string Credentials::to_string() const
{
    return unique_identifier_ + ":" + bytes_to_hex(identifier_) + ":" +
           bytes_to_hex(bytes_from_str(pairing_id_)) + ":" + bytes_to_hex(public_key_) + ":" +
           bytes_to_hex(encryption_key_);
}

Bytes Credentials::encrypt(const Bytes &message)
{
    Bytes result;
    size_t offset = 0;
    while (offset < message.size()) {
        const size_t length = std::min<size_t>(message.size() - offset, 1024);
        Bytes length_bytes = pack_u16_le(static_cast<uint16_t>(length));

        Bytes nonce = pack_u64_le(encrypt_count_);
        bytes_prepend(nonce, 4, 0);

        auto enc = encrypt_and_seal(bytes_slice(message, offset, length), &length_bytes, nonce, write_key_);
        if (enc.first.empty())
            return {};

        bytes_append(result, length_bytes);
        bytes_append(result, enc.first);
        bytes_append(result, enc.second);
        offset += length;
        ++encrypt_count_;
    }
    return result;
}

Bytes Credentials::decrypt(const Bytes &message)
{
    Bytes result;
    size_t offset = 0;
    while (offset < message.size()) {
        if (offset + 2 > message.size())
            break;
        Bytes length_bytes = bytes_slice(message, offset, 2);
        const uint16_t length = unpack_u16_le(length_bytes);
        if (offset + 2 + length + 16 > message.size())
            break;

        Bytes cipher = bytes_slice(message, offset + 2, length);
        Bytes mac = bytes_slice(message, offset + 2 + length, 16);

        Bytes nonce = pack_u64_le(decrypt_count_);
        bytes_prepend(nonce, 4, 0);

        Bytes plain = verify_and_decrypt(cipher, mac, &length_bytes, nonce, read_key_);
        if (plain.empty())
            return {};

        bytes_append(result, plain);
        offset += 2 + length + 16;
        ++decrypt_count_;
    }
    return result;
}

Bytes Credentials::encrypt_audio(const Bytes &audio, const Bytes *aad, uint64_t nonce)
{
    Bytes nonce_bytes = pack_u64_le(nonce);
    bytes_prepend(nonce_bytes, 4, 0);

    auto enc = encrypt_and_seal(audio, aad, nonce_bytes, write_key_);
    if (enc.first.empty())
        return {};

    Bytes result = std::move(enc.first);
    bytes_append(result, enc.second);
    bytes_append(result, pack_u64_le(nonce));
    return result;
}

} /* namespace akicast::homekit */
