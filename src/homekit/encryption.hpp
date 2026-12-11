#pragma once

#include "bytes.hpp"

#include <string>
#include <utility>

namespace akicast::homekit {

std::pair<Bytes, Bytes> encrypt_and_seal(const Bytes &plain, const Bytes *aad,
                                         const Bytes &nonce, const Bytes &key);

Bytes verify_and_decrypt(const Bytes &cipher, const Bytes &mac, const Bytes *aad,
                         const Bytes &nonce, const Bytes &key);

Bytes hkdf(const std::string &hash_alg, const Bytes &salt, const Bytes &ikm,
           const Bytes &info, int size);

} /* namespace akicast::homekit */
