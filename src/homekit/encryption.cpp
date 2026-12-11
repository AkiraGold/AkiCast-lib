#include "homekit/encryption.hpp"

#include <openssl/evp.h>
#include <openssl/hmac.h>

namespace akicast::homekit {

static Bytes pad_nonce_12(const Bytes &nonce)
{
    Bytes n = nonce;
    if (n.size() == 8)
        bytes_prepend(n, 4, 0);
    return n;
}

std::pair<Bytes, Bytes> encrypt_and_seal(const Bytes &plain, const Bytes *aad,
                                         const Bytes &nonce, const Bytes &key)
{
    const Bytes nonce_buf = pad_nonce_12(nonce);
    if (nonce_buf.size() != 12 || key.size() != 32)
        return {};

    EVP_CIPHER_CTX *ctx = EVP_CIPHER_CTX_new();
    if (!ctx)
        return {};

    if (EVP_EncryptInit_ex(ctx, EVP_chacha20_poly1305(), nullptr, key.data(), nonce_buf.data()) != 1) {
        EVP_CIPHER_CTX_free(ctx);
        return {};
    }

    if (aad && !aad->empty()) {
        int len = 0;
        if (EVP_EncryptUpdate(ctx, nullptr, &len, aad->data(), static_cast<int>(aad->size())) != 1) {
            EVP_CIPHER_CTX_free(ctx);
            return {};
        }
    }

    Bytes cipher(plain.size() + static_cast<size_t>(EVP_CIPHER_CTX_block_size(ctx)), 0);
    int out_len = 0;
    if (EVP_EncryptUpdate(ctx, cipher.data(), &out_len, plain.data(), static_cast<int>(plain.size())) != 1) {
        EVP_CIPHER_CTX_free(ctx);
        return {};
    }
    int final_len = 0;
    if (EVP_EncryptFinal_ex(ctx, cipher.data() + out_len, &final_len) != 1) {
        EVP_CIPHER_CTX_free(ctx);
        return {};
    }
    cipher.resize(static_cast<size_t>(out_len + final_len));

    Bytes mac(16, 0);
    if (EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_AEAD_GET_TAG, 16, mac.data()) != 1) {
        EVP_CIPHER_CTX_free(ctx);
        return {};
    }

    EVP_CIPHER_CTX_free(ctx);
    return {std::move(cipher), std::move(mac)};
}

Bytes verify_and_decrypt(const Bytes &cipher, const Bytes &mac, const Bytes *aad,
                         const Bytes &nonce, const Bytes &key)
{
    const Bytes nonce_buf = pad_nonce_12(nonce);
    if (nonce_buf.size() != 12 || key.size() != 32 || mac.size() != 16)
        return {};

    EVP_CIPHER_CTX *ctx = EVP_CIPHER_CTX_new();
    if (!ctx)
        return {};

    if (EVP_DecryptInit_ex(ctx, EVP_chacha20_poly1305(), nullptr, key.data(), nonce_buf.data()) != 1) {
        EVP_CIPHER_CTX_free(ctx);
        return {};
    }

    if (aad && !aad->empty()) {
        int len = 0;
        if (EVP_DecryptUpdate(ctx, nullptr, &len, aad->data(), static_cast<int>(aad->size())) != 1) {
            EVP_CIPHER_CTX_free(ctx);
            return {};
        }
    }

    Bytes plain(cipher.size() + static_cast<size_t>(EVP_CIPHER_CTX_block_size(ctx)), 0);
    int out_len = 0;
    if (EVP_DecryptUpdate(ctx, plain.data(), &out_len, cipher.data(), static_cast<int>(cipher.size())) != 1) {
        EVP_CIPHER_CTX_free(ctx);
        return {};
    }

    if (EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_AEAD_SET_TAG, 16,
                            const_cast<uint8_t *>(mac.data())) != 1) {
        EVP_CIPHER_CTX_free(ctx);
        return {};
    }

    int final_len = 0;
    if (EVP_DecryptFinal_ex(ctx, plain.data() + out_len, &final_len) != 1) {
        EVP_CIPHER_CTX_free(ctx);
        return {};
    }
    plain.resize(static_cast<size_t>(out_len + final_len));
    EVP_CIPHER_CTX_free(ctx);
    return plain;
}

Bytes hkdf(const std::string &hash_alg, const Bytes &salt, const Bytes &ikm,
           const Bytes &info, int size)
{
    const EVP_MD *md = nullptr;
    if (hash_alg == "sha512")
        md = EVP_sha512();
    else if (hash_alg == "sha256")
        md = EVP_sha256();
    else
        return {};

    const int hash_len = EVP_MD_size(md);
    const int num_blocks = (size + hash_len - 1) / hash_len;

    Bytes prk(static_cast<size_t>(hash_len), 0);
    unsigned int prk_len = 0;
    if (HMAC(md, salt.data(), static_cast<int>(salt.size()), ikm.data(), ikm.size(),
             prk.data(), &prk_len) == nullptr)
        return {};
    prk.resize(prk_len);

    Bytes output;
    Bytes prev;
    for (int i = 0; i < num_blocks; ++i) {
        HMAC_CTX *hmac = HMAC_CTX_new();
        if (!hmac)
            return {};
        if (HMAC_Init_ex(hmac, prk.data(), static_cast<int>(prk.size()), md, nullptr) != 1) {
            HMAC_CTX_free(hmac);
            return {};
        }
        if (!prev.empty())
            HMAC_Update(hmac, prev.data(), prev.size());
        HMAC_Update(hmac, info.data(), info.size());
        const unsigned char counter = static_cast<unsigned char>(i + 1);
        HMAC_Update(hmac, &counter, 1);

        Bytes block(static_cast<size_t>(hash_len), 0);
        unsigned int block_len = 0;
        if (HMAC_Final(hmac, block.data(), &block_len) != 1) {
            HMAC_CTX_free(hmac);
            return {};
        }
        block.resize(block_len);
        prev = block;
        bytes_append(output, block);
        HMAC_CTX_free(hmac);
    }

    output.resize(static_cast<size_t>(size));
    return output;
}

} /* namespace akicast::homekit */
