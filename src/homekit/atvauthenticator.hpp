#pragma once

#include "bytes.hpp"

namespace akicast::homekit {

bool atv_verifier(const Bytes &ed25519_private_key, Bytes &verifier_body, Bytes &x25519_private_key,
                  Bytes &x25519_public_key);

Bytes atv_shared(const Bytes &x25519_private_key, const Bytes &device_x25519_public);
Bytes atv_create_signature(const Bytes &ed25519_private_key, const Bytes &x25519_public_key,
                           const Bytes &device_x25519_public);
Bytes atv_encrypt_signature(const Bytes &shared_secret, const Bytes &device_data,
                            const Bytes &signature);

Bytes atv_ed25519_public_key(const Bytes &ed25519_private_key);
Bytes atv_pair_verify_aes_key(const Bytes &shared_secret);
Bytes atv_pair_verify_aes_iv(const Bytes &shared_secret);

} /* namespace akicast::homekit */
