#pragma once

#include "bytes.hpp"

#include <openssl/evp.h>

#include <cstdint>
#include <memory>
#include <span>

namespace akicast::homekit {

class Credentials {
public:
    explicit Credentials(Bytes key);

    Bytes encrypt(const Bytes &message);
    Bytes decrypt(const Bytes &message);
    bool encrypt_audio(const Bytes &audio, std::span<const uint8_t> aad, uint64_t nonce, Bytes &out);

    void set_write_key(const Bytes &key);
    void set_read_key(const Bytes &key) { read_key_ = key; }
    const Bytes &write_key() const { return write_key_; }

private:
    uint64_t encrypt_count_ = 0;
    uint64_t decrypt_count_ = 0;
    Bytes write_key_;
    Bytes read_key_;
    std::unique_ptr<EVP_CIPHER_CTX, decltype(&EVP_CIPHER_CTX_free)> audio_cipher_{nullptr,
                                                                               EVP_CIPHER_CTX_free};
};

}
