#include "crypto/ed25519.hpp"

#include <openssl/evp.h>

namespace akicast::crypto {

bool ed25519_generate_keypair(Bytes &public_key, Bytes &private_key)
{
    EVP_PKEY_CTX *ctx = EVP_PKEY_CTX_new_id(EVP_PKEY_ED25519, nullptr);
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

Bytes ed25519_public_key(const Bytes &private_key)
{
    if (private_key.size() != 32)
        return {};

    EVP_PKEY *pkey = EVP_PKEY_new_raw_private_key(EVP_PKEY_ED25519, nullptr, private_key.data(), 32);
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

Bytes ed25519_sign(const Bytes &message, const Bytes &private_key)
{
    if (private_key.size() != 32)
        return {};

    EVP_PKEY *pkey = EVP_PKEY_new_raw_private_key(EVP_PKEY_ED25519, nullptr, private_key.data(), 32);
    if (!pkey)
        return {};

    EVP_MD_CTX *md = EVP_MD_CTX_new();
    if (!md) {
        EVP_PKEY_free(pkey);
        return {};
    }

    if (EVP_DigestSignInit(md, nullptr, nullptr, nullptr, pkey) != 1) {
        EVP_MD_CTX_free(md);
        EVP_PKEY_free(pkey);
        return {};
    }

    size_t sig_len = 64;
    Bytes signature(64, 0);
    if (EVP_DigestSign(md, signature.data(), &sig_len, message.data(), message.size()) != 1) {
        EVP_MD_CTX_free(md);
        EVP_PKEY_free(pkey);
        return {};
    }
    signature.resize(sig_len);

    EVP_MD_CTX_free(md);
    EVP_PKEY_free(pkey);
    return signature;
}

bool ed25519_verify(const Bytes &message, const Bytes &signature, const Bytes &public_key)
{
    if (public_key.size() != 32 || signature.size() != 64)
        return false;

    EVP_PKEY *pkey = EVP_PKEY_new_raw_public_key(EVP_PKEY_ED25519, nullptr, public_key.data(), 32);
    if (!pkey)
        return false;

    EVP_MD_CTX *md = EVP_MD_CTX_new();
    if (!md) {
        EVP_PKEY_free(pkey);
        return false;
    }

    if (EVP_DigestVerifyInit(md, nullptr, nullptr, nullptr, pkey) != 1) {
        EVP_MD_CTX_free(md);
        EVP_PKEY_free(pkey);
        return false;
    }

    const int ok = EVP_DigestVerify(md, signature.data(), signature.size(), message.data(), message.size());
    EVP_MD_CTX_free(md);
    EVP_PKEY_free(pkey);
    return ok == 1;
}

} /* namespace akicast::crypto */
