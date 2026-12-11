#include "homekit/atvauthenticator.hpp"

#include "crypto/ed25519.hpp"
#include "crypto/x25519.hpp"
#include "homekit/encryption.hpp"
#include "homekit/util.hpp"

#include <openssl/evp.h>

namespace akicast::homekit {

Bytes atv_ed25519_public_key(const Bytes &ed25519_private_key)
{
    const Bytes key = maybe_hex_key(ed25519_private_key, 32);
    if (key.size() != 32)
        return {};
    return crypto::ed25519_public_key(key);
}

Bytes atv_pair_verify_aes_key(const Bytes &shared_secret)
{
    const Bytes secret = maybe_hex_key(shared_secret, 32);
    return hkdf("sha512", {}, secret, bytes_from_str("Pair-Verify-AES-Key"), 16);
}

Bytes atv_pair_verify_aes_iv(const Bytes &shared_secret)
{
    const Bytes secret = maybe_hex_key(shared_secret, 32);
    return hkdf("sha512", {}, secret, bytes_from_str("Pair-Verify-AES-IV"), 16);
}

bool atv_verifier(const Bytes &ed25519_private_key, Bytes &verifier_body, Bytes &x25519_private_key,
                  Bytes &x25519_public_key)
{
    const Bytes ed_priv = maybe_hex_key(ed25519_private_key, 32);
    if (ed_priv.size() != 32)
        return false;

    if (!crypto::x25519_generate_keypair(x25519_public_key, x25519_private_key))
        return false;

    const Bytes ed_pub = crypto::ed25519_public_key(ed_priv);
    if (ed_pub.empty())
        return false;

    verifier_body = {0x01, 0x00, 0x00, 0x00};
    bytes_append(verifier_body, x25519_public_key);
    bytes_append(verifier_body, ed_pub);
    return true;
}

Bytes atv_shared(const Bytes &x25519_private_key, const Bytes &device_x25519_public)
{
    const Bytes our = maybe_hex_key(x25519_private_key, 32);
    const Bytes peer = maybe_hex_key(device_x25519_public, 32);
    if (our.size() != 32 || peer.size() != 32)
        return {};
    return crypto::x25519_shared_secret(our, peer);
}

Bytes atv_create_signature(const Bytes &ed25519_private_key, const Bytes &x25519_public_key,
                           const Bytes &device_x25519_public)
{
    const Bytes ed_priv = maybe_hex_key(ed25519_private_key, 32);
    const Bytes our_pub = maybe_hex_key(x25519_public_key, 32);
    const Bytes peer_pub = maybe_hex_key(device_x25519_public, 32);
    return crypto::ed25519_sign(bytes_concat(our_pub, peer_pub), ed_priv);
}

Bytes atv_encrypt_signature(const Bytes &shared_secret, const Bytes &device_data,
                            const Bytes &signature)
{
    Bytes sig = signature;
    if (signature.size() == 128)
        sig = maybe_hex_key(signature, 64);

    const Bytes aes_key = atv_pair_verify_aes_key(shared_secret);
    const Bytes aes_iv = atv_pair_verify_aes_iv(shared_secret);
    if (aes_key.empty() || aes_iv.empty())
        return {};

    EVP_CIPHER_CTX *ctx = EVP_CIPHER_CTX_new();
    if (!ctx)
        return {};

    if (EVP_EncryptInit_ex(ctx, EVP_aes_128_ctr(), nullptr, aes_key.data(), aes_iv.data()) != 1) {
        EVP_CIPHER_CTX_free(ctx);
        return {};
    }

    int len = 0;
    if (!device_data.empty()) {
        Bytes discard(device_data.size(), 0);
        EVP_EncryptUpdate(ctx, discard.data(), &len, device_data.data(),
                          static_cast<int>(device_data.size()));
    }

    Bytes encrypted(sig.size(), 0);
    if (EVP_EncryptUpdate(ctx, encrypted.data(), &len, sig.data(), static_cast<int>(sig.size())) != 1) {
        EVP_CIPHER_CTX_free(ctx);
        return {};
    }
    int final_len = 0;
    if (EVP_EncryptFinal_ex(ctx, encrypted.data() + len, &final_len) != 1) {
        EVP_CIPHER_CTX_free(ctx);
        return {};
    }
    encrypted.resize(static_cast<size_t>(len + final_len));
    EVP_CIPHER_CTX_free(ctx);
    return encrypted;
}

} /* namespace akicast::homekit */
