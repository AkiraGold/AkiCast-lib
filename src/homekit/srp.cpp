#include "homekit/srp.hpp"

#include <openssl/bn.h>
#include <openssl/evp.h>

#include <cstring>

namespace akicast::homekit {

static const char *HAP_N_HEX =
    "FFFFFFFFFFFFFFFFC90FDAA22168C234C4C6628B80DC1CD129024E08"
    "8A67CC74020BBEA63B139B22514A08798E3404DDEF9519B3CD3A431B"
    "302B0A6DF25F14374FE1356D6D51C245E485B576625E7EC6F44C42E9"
    "A637ED6B0BFF5CB6F406B7EDEE386BFB5A899FA5AE9F24117C4B1FE6"
    "49286651ECE45B3DC2007CB8A163BF0598DA48361C55D39A69163FA8"
    "FD24CF5F83655D23DCA3AD961C62F356208552BB9ED529077096966D"
    "670C354E4ABC9804F1746C08CA18217C32905E462E36CE3BE39E772C"
    "180E86039B2783A2EC07A28FB5C55DF06F4C52C9DE2BCBF695581718"
    "3995497CEA956AE515D2261898FA051015728E5A8AAAC42DAD33170D"
    "04507A33A85521ABDF1CBA64ECFB850458DBEF0A8AEA71575D060C7D"
    "B3970F85A6E1E4C7ABF5AE8CDB0933D71E8C94E04A25619DCEE3D226"
    "1AD2EE6BF12FFA06D98A0864D87602733EC86A64521F2B18177B200C"
    "BBE117577A615D6C770988C0BAD946E208E24FA074E5AB3143DB5BFC"
    "E0FD108E4B82D120A93AD2CAFFFFFFFFFFFFFFFF";

constexpr int HAP_N_BYTES = 384;

static Bytes sha512(const Bytes &data)
{
    Bytes out(64, 0);
    EVP_MD_CTX *ctx = EVP_MD_CTX_new();
    if (!ctx)
        return {};
    unsigned int len = 64;
    if (EVP_DigestInit_ex(ctx, EVP_sha512(), nullptr) != 1 ||
        EVP_DigestUpdate(ctx, data.data(), data.size()) != 1 ||
        EVP_DigestFinal_ex(ctx, out.data(), &len) != 1) {
        EVP_MD_CTX_free(ctx);
        return {};
    }
    EVP_MD_CTX_free(ctx);
    out.resize(64);
    return out;
}

static Bytes pad_to_n(const BIGNUM *bn, int byte_len)
{
    const int n = BN_num_bytes(bn);
    if (n > byte_len)
        return {};
    Bytes buf(static_cast<size_t>(byte_len), 0);
    BN_bn2bin(bn, buf.data() + (byte_len - n));
    return buf;
}

static Bytes bn_to_minimal(const BIGNUM *bn)
{
    const int n = BN_num_bytes(bn);
    if (n <= 0)
        return {};
    Bytes buf(static_cast<size_t>(n), 0);
    BN_bn2bin(bn, buf.data());
    return buf;
}

static Bytes pad_side(Bytes buf, int len)
{
    if (static_cast<int>(buf.size()) < len)
        bytes_prepend(buf, static_cast<size_t>(len) - buf.size(), 0);
    else if (static_cast<int>(buf.size()) > len)
        buf = bytes_right(buf, static_cast<size_t>(len));
    return buf;
}

struct SrpClient::Impl {
    BIGNUM *N = nullptr;
    BIGNUM *g = nullptr;
    BIGNUM *k = nullptr;
    BIGNUM *x = nullptr;
    BIGNUM *a = nullptr;
    BIGNUM *A_bn = nullptr;
    BIGNUM *B_bn = nullptr;
    BIGNUM *u = nullptr;
    BIGNUM *S_bn = nullptr;
    BN_CTX *ctx = nullptr;

    Impl() { ctx = BN_CTX_new(); }
    ~Impl()
    {
        BN_CTX_free(ctx);
        BN_free(S_bn);
        BN_free(u);
        BN_free(B_bn);
        BN_free(A_bn);
        BN_free(a);
        BN_free(x);
        BN_free(k);
        BN_free(g);
        BN_free(N);
    }
};

static BIGNUM *get_x(const Bytes &salt, const Bytes &I, const Bytes &P)
{
    Bytes ip = I;
    ip.push_back(':');
    bytes_append(ip, P);
    const Bytes hash_ip = sha512(ip);
    if (hash_ip.empty())
        return nullptr;
    const Bytes hash_x = sha512(bytes_concat(salt, hash_ip));
    if (hash_x.empty())
        return nullptr;
    BIGNUM *x = BN_new();
    if (!BN_bin2bn(hash_x.data(), static_cast<int>(hash_x.size()), x)) {
        BN_free(x);
        return nullptr;
    }
    return x;
}

static BIGNUM *get_k(BIGNUM *N, BIGNUM *g)
{
    const Bytes n_pad = pad_to_n(N, HAP_N_BYTES);
    const Bytes g_pad = pad_to_n(g, HAP_N_BYTES);
    if (n_pad.empty() || g_pad.empty())
        return nullptr;
    const Bytes k_buf = sha512(bytes_concat(n_pad, g_pad));
    if (k_buf.empty())
        return nullptr;
    BIGNUM *k = BN_new();
    if (!BN_bin2bn(k_buf.data(), static_cast<int>(k_buf.size()), k)) {
        BN_free(k);
        return nullptr;
    }
    return k;
}

static BIGNUM *get_u(const Bytes &A_buf, const Bytes &B_buf)
{
    const Bytes a_pad = pad_side(A_buf, HAP_N_BYTES);
    const Bytes b_pad = pad_side(B_buf, HAP_N_BYTES);
    const Bytes u_buf = sha512(bytes_concat(a_pad, b_pad));
    if (u_buf.empty())
        return nullptr;
    BIGNUM *u = BN_new();
    if (!BN_bin2bn(u_buf.data(), static_cast<int>(u_buf.size()), u)) {
        BN_free(u);
        return nullptr;
    }
    return u;
}

static BIGNUM *client_get_S(BIGNUM *N, BIGNUM *g, BIGNUM *k, BIGNUM *x, BIGNUM *a, BIGNUM *B_bn,
                            BIGNUM *u, BN_CTX *ctx)
{
    BIGNUM *gx = BN_new();
    BIGNUM *kgx = BN_new();
    BIGNUM *B_kgx = BN_new();
    BIGNUM *ux = BN_new();
    BIGNUM *a_ux = BN_new();
    BIGNUM *S = nullptr;
    if (!gx || !kgx || !B_kgx || !ux || !a_ux)
        goto cleanup;
    if (!BN_mod_exp(gx, g, x, N, ctx))
        goto cleanup;
    if (!BN_mod_mul(kgx, k, gx, N, ctx))
        goto cleanup;
    if (!BN_mod_sub(B_kgx, B_bn, kgx, N, ctx))
        goto cleanup;
    if (!BN_mod_mul(ux, u, x, N, ctx))
        goto cleanup;
    if (!BN_mod_add(a_ux, a, ux, N, ctx))
        goto cleanup;
    S = BN_new();
    if (!S || !BN_mod_exp(S, B_kgx, a_ux, N, ctx)) {
        BN_free(S);
        S = nullptr;
    }
cleanup:
    BN_free(gx);
    BN_free(kgx);
    BN_free(B_kgx);
    BN_free(ux);
    BN_free(a_ux);
    return S;
}

static Bytes get_M1_hap(BIGNUM *N, BIGNUM *g, const Bytes &I, const Bytes &s, const Bytes &A_buf,
                        const Bytes &B_buf, const Bytes &K_buf)
{
    const Bytes hN = sha512(bn_to_minimal(N));
    const Bytes hG = sha512(bn_to_minimal(g));
    if (hN.size() != 64 || hG.size() != 64)
        return {};
    Bytes hNxor(64, 0);
    for (size_t i = 0; i < 64; ++i)
        hNxor[i] = static_cast<uint8_t>(hN[i] ^ hG[i]);
    const Bytes hU = sha512(I);
    if (hU.empty())
        return {};
    const Bytes a_pad = pad_side(A_buf, HAP_N_BYTES);
    const Bytes b_pad = pad_side(B_buf, HAP_N_BYTES);
    return sha512(bytes_concat(
        bytes_concat(bytes_concat(bytes_concat(bytes_concat(hNxor, hU), s), a_pad), b_pad), K_buf));
}

SrpClient::SrpClient(const Bytes &salt, const Bytes &identity, const Bytes &password,
                     const Bytes &secret1)
    : salt_(salt)
    , identity_(identity)
    , impl_(new Impl)
{
    impl_->N = BN_new();
    impl_->g = BN_new();
    if (!impl_->N || !BN_hex2bn(&impl_->N, HAP_N_HEX) || !BN_set_word(impl_->g, 5))
        return;
    impl_->k = get_k(impl_->N, impl_->g);
    impl_->x = get_x(salt_, identity_, password);
    impl_->a = BN_new();
    if (!impl_->a || secret1.size() < 32 ||
        !BN_bin2bn(secret1.data(), 32, impl_->a))
        return;
    impl_->A_bn = BN_new();
    if (!impl_->A_bn || !BN_mod_exp(impl_->A_bn, impl_->g, impl_->a, impl_->N, impl_->ctx))
        return;
    A_ = pad_to_n(impl_->A_bn, HAP_N_BYTES);
}

SrpClient::~SrpClient()
{
    delete impl_;
}

Bytes SrpClient::compute_A() const
{
    return A_;
}

bool SrpClient::set_B(const Bytes &B)
{
    if (!impl_->N || !impl_->g || !impl_->k || !impl_->x || !impl_->a)
        return false;
    B_ = B;
    impl_->B_bn = BN_new();
    if (!impl_->B_bn || !BN_bin2bn(B.data(), static_cast<int>(B.size()), impl_->B_bn)) {
        BN_free(impl_->B_bn);
        impl_->B_bn = nullptr;
        return false;
    }
    BIGNUM *zero = BN_new();
    BN_zero(zero);
    if (BN_cmp(impl_->B_bn, zero) <= 0 || BN_cmp(impl_->B_bn, impl_->N) >= 0) {
        BN_free(zero);
        return false;
    }
    BN_free(zero);

    impl_->u = get_u(A_, B_);
    if (!impl_->u)
        return false;
    impl_->S_bn = client_get_S(impl_->N, impl_->g, impl_->k, impl_->x, impl_->a, impl_->B_bn, impl_->u,
                               impl_->ctx);
    if (!impl_->S_bn)
        return false;
    const Bytes S_buf = pad_to_n(impl_->S_bn, HAP_N_BYTES);
    K_ = sha512(S_buf);
    if (K_.empty())
        return false;
    M1_ = get_M1_hap(impl_->N, impl_->g, identity_, salt_, A_, B_, K_);
    if (M1_.empty())
        return false;
    M2_ = sha512(bytes_concat(bytes_concat(A_, M1_), K_));
    b_set_ = true;
    return true;
}

Bytes SrpClient::compute_M1() const
{
    return M1_;
}

bool SrpClient::check_M2(const Bytes &M2) const
{
    if (!b_set_ || M2_.size() != M2.size())
        return false;
    volatile unsigned char diff = 0;
    for (size_t i = 0; i < M2_.size(); ++i)
        diff |= static_cast<unsigned char>(M2_[i] ^ M2[i]);
    return diff == 0;
}

Bytes SrpClient::compute_K() const
{
    return K_;
}

} /* namespace akicast::homekit */
