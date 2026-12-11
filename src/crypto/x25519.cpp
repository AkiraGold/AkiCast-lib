#include "crypto/x25519.hpp"

#include <openssl/evp.h>

namespace akicast::crypto {

bool x25519_generate_keypair(Bytes &public_key, Bytes &private_key)
{
    EVP_PKEY_CTX *ctx = EVP_PKEY_CTX_new_id(EVP_PKEY_X25519, nullptr);
    if (!ctx)
        return false;

    if (EVP_PKEY_keygen_init(ctx) <= 0) {
        EVP_PKEY_CTX_free(ctx);
        return false;
    }

    EVP_PKEY *pkey = nullptr;
    if (EVP_PKEY_keygen(ctx, &pkey) <= 0) {
        EVP_PKEY_CTX_free(ctx);
        return false;
    }

    size_t priv_len = 32;
    private_key.assign(32, 0);
    if (EVP_PKEY_get_raw_private_key(pkey, private_key.data(), &priv_len) != 1) {
        EVP_PKEY_free(pkey);
        EVP_PKEY_CTX_free(ctx);
        private_key.clear();
        return false;
    }
    private_key.resize(priv_len);

    size_t pub_len = 32;
    public_key.assign(32, 0);
    if (EVP_PKEY_get_raw_public_key(pkey, public_key.data(), &pub_len) != 1) {
        EVP_PKEY_free(pkey);
        EVP_PKEY_CTX_free(ctx);
        public_key.clear();
        private_key.clear();
        return false;
    }
    public_key.resize(pub_len);

    EVP_PKEY_free(pkey);
    EVP_PKEY_CTX_free(ctx);
    return true;
}

Bytes x25519_public_key(const Bytes &private_key)
{
    if (private_key.size() != 32)
        return {};

    EVP_PKEY *pkey = EVP_PKEY_new_raw_private_key(EVP_PKEY_X25519, nullptr, private_key.data(), 32);
    if (!pkey)
        return {};

    Bytes public_key(32, 0);
    size_t pub_len = 32;
    if (EVP_PKEY_get_raw_public_key(pkey, public_key.data(), &pub_len) != 1) {
        EVP_PKEY_free(pkey);
        return {};
    }
    public_key.resize(pub_len);
    EVP_PKEY_free(pkey);
    return public_key;
}

Bytes x25519_shared_secret(const Bytes &our_private_key, const Bytes &peer_public_key)
{
    if (our_private_key.size() != 32 || peer_public_key.size() != 32)
        return {};

    EVP_PKEY *our_key = EVP_PKEY_new_raw_private_key(EVP_PKEY_X25519, nullptr, our_private_key.data(), 32);
    if (!our_key)
        return {};

    EVP_PKEY *peer_key = EVP_PKEY_new_raw_public_key(EVP_PKEY_X25519, nullptr, peer_public_key.data(), 32);
    if (!peer_key) {
        EVP_PKEY_free(our_key);
        return {};
    }

    EVP_PKEY_CTX *ctx = EVP_PKEY_CTX_new(our_key, nullptr);
    if (!ctx) {
        EVP_PKEY_free(our_key);
        EVP_PKEY_free(peer_key);
        return {};
    }

    if (EVP_PKEY_derive_init(ctx) <= 0 || EVP_PKEY_derive_set_peer(ctx, peer_key) <= 0) {
        EVP_PKEY_CTX_free(ctx);
        EVP_PKEY_free(our_key);
        EVP_PKEY_free(peer_key);
        return {};
    }

    size_t secret_len = 32;
    Bytes shared(32, 0);
    if (EVP_PKEY_derive(ctx, shared.data(), &secret_len) <= 0) {
        EVP_PKEY_CTX_free(ctx);
        EVP_PKEY_free(our_key);
        EVP_PKEY_free(peer_key);
        return {};
    }
    shared.resize(secret_len);

    EVP_PKEY_CTX_free(ctx);
    EVP_PKEY_free(our_key);
    EVP_PKEY_free(peer_key);
    return shared;
}

} /* namespace akicast::crypto */
