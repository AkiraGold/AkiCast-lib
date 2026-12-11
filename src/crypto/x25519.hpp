#pragma once

#include "bytes.hpp"

namespace akicast::crypto {

bool x25519_generate_keypair(Bytes &public_key, Bytes &private_key);
Bytes x25519_public_key(const Bytes &private_key);
Bytes x25519_shared_secret(const Bytes &our_private_key, const Bytes &peer_public_key);

} /* namespace akicast::crypto */
