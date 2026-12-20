#include "homekit/credentials.hpp"

#include "homekit/encryption.hpp"
#include "homekit/number.hpp"

#include <algorithm>
#include <array>
#include <climits>

namespace akicast::homekit {

Credentials::Credentials(Bytes key)
    : write_key_(key)
    , read_key_(std::move(key))
{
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

void Credentials::set_write_key(const Bytes &key)
{
    write_key_ = key;
    audio_cipher_.reset();
}

bool Credentials::encrypt_audio(const Bytes &audio, std::span<const uint8_t> aad, uint64_t nonce,
                                Bytes &out)
{
    if (write_key_.size() != 32 || audio.size() > INT_MAX || aad.size() > INT_MAX)
        return false;

    std::array<uint8_t, 12> iv{};
    for (size_t i = 0; i < 8; ++i)
        iv[4 + i] = static_cast<uint8_t>(nonce >> (8 * i));

    const bool first = !audio_cipher_;
    if (first)
        audio_cipher_.reset(EVP_CIPHER_CTX_new());
    auto *ctx = audio_cipher_.get();
    out.resize(audio.size() + 16 + 8);
    int written = 0;
    int final = 0;
    if (!ctx ||
        EVP_EncryptInit_ex(ctx, first ? EVP_chacha20_poly1305() : nullptr, nullptr,
                           first ? write_key_.data() : nullptr, iv.data()) != 1 ||
        (!aad.empty() && EVP_EncryptUpdate(ctx, nullptr, &written, aad.data(),
                                          static_cast<int>(aad.size())) != 1) ||
        EVP_EncryptUpdate(ctx, out.data(), &written, audio.data(), static_cast<int>(audio.size())) != 1 ||
        EVP_EncryptFinal_ex(ctx, out.data() + written, &final) != 1 ||
        static_cast<size_t>(written) + static_cast<size_t>(final) != audio.size() ||
        EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_AEAD_GET_TAG, 16, out.data() + audio.size()) != 1) {
        audio_cipher_.reset();
        out.clear();
        return false;
    }
    std::copy(iv.begin() + 4, iv.end(), out.end() - 8);
    return true;
}

}
