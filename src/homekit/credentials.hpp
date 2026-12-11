#pragma once

#include "bytes.hpp"

#include <cstdint>
#include <string>

namespace akicast::homekit {

class Credentials {
public:
    Credentials(std::string unique_identifier, Bytes identifier, std::string pairing_id,
                 Bytes public_key, Bytes encryption_key);

    static Credentials parse(const std::string &text);
    std::string to_string() const;

    Bytes encrypt(const Bytes &message);
    Bytes decrypt(const Bytes &message);
    Bytes encrypt_audio(const Bytes &audio, const Bytes *aad, uint64_t nonce);

    void set_write_key(const Bytes &key) { write_key_ = key; }
    void set_read_key(const Bytes &key) { read_key_ = key; }
    const Bytes &write_key() const { return write_key_; }
    const Bytes &read_key() const { return read_key_; }

    const std::string &unique_identifier() const { return unique_identifier_; }
    const Bytes &identifier() const { return identifier_; }
    const std::string &pairing_id() const { return pairing_id_; }
    const Bytes &public_key() const { return public_key_; }
    const Bytes &encryption_key() const { return encryption_key_; }

private:
    std::string unique_identifier_;
    Bytes identifier_;
    std::string pairing_id_;
    Bytes public_key_;
    Bytes encryption_key_;
    uint64_t encrypt_count_ = 0;
    uint64_t decrypt_count_ = 0;
    Bytes write_key_;
    Bytes read_key_;
};

} /* namespace akicast::homekit */
