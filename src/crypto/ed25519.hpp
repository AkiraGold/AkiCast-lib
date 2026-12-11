#pragma once

#include "bytes.hpp"

namespace akicast::crypto {

bool ed25519_generate_keypair(Bytes &public_key, Bytes &private_key);
Bytes ed25519_public_key(const Bytes &private_key);
Bytes ed25519_sign(const Bytes &message, const Bytes &private_key);
bool ed25519_verify(const Bytes &message, const Bytes &signature, const Bytes &public_key);

} /* namespace akicast::crypto */
