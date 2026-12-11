#include "crypto/ed25519.hpp"
#include "crypto/x25519.hpp"
#include "homekit/bplist.hpp"
#include "homekit/credentials.hpp"
#include "homekit/encryption.hpp"
#include "homekit/number.hpp"
#include "homekit/tlv.hpp"
#include "homekit/util.hpp"

#include <cstdio>
#include <cstdlib>

using namespace akicast;
using namespace akicast::crypto;
using namespace akicast::homekit;

static int fails = 0;

static void expect(bool ok, const char *msg)
{
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", msg);
        ++fails;
    } else {
        std::printf("ok: %s\n", msg);
    }
}

int main()
{
    Bytes pub, priv;
    expect(ed25519_generate_keypair(pub, priv), "ed25519 keygen");
    expect(pub.size() == 32 && priv.size() == 32, "ed25519 sizes");
    const Bytes msg = bytes_from_str("akicast");
    const Bytes sig = ed25519_sign(msg, priv);
    expect(sig.size() == 64, "ed25519 sig size");
    expect(ed25519_verify(msg, sig, pub), "ed25519 verify");
    expect(ed25519_public_key(priv) == pub, "ed25519 pub from priv");

    Bytes a_pub, a_priv, b_pub, b_priv;
    expect(x25519_generate_keypair(a_pub, a_priv), "x25519 A");
    expect(x25519_generate_keypair(b_pub, b_priv), "x25519 B");
    const Bytes ab = x25519_shared_secret(a_priv, b_pub);
    const Bytes ba = x25519_shared_secret(b_priv, a_pub);
    expect(ab.size() == 32 && ab == ba, "x25519 shared match");

    const Bytes packed = pack_u16_le(0x1234);
    expect(unpack_u16_le(packed) == 0x1234, "u16 le");
    const Bytes p64 = pack_u64_le(0x0102030405060708ULL);
    expect(unpack_u64_le(p64) == 0x0102030405060708ULL, "u64 le");

    const Bytes tlv = tlv_encode(Sequence, Bytes{0x01}, {{PublicKey, Bytes(32, 0xab)}});
    auto decoded = tlv_decode(tlv);
    expect(decoded[Sequence] == Bytes{0x01}, "tlv sequence");
    expect(decoded[PublicKey].size() == 32, "tlv pubkey");

    const Bytes key(32, 0x11);
    const Bytes nonce(8, 0x22);
    const Bytes plain = bytes_from_str("hello-homekit");
    auto sealed = encrypt_and_seal(plain, nullptr, nonce, key);
    expect(!sealed.first.empty() && sealed.second.size() == 16, "chacha seal");
    const Bytes opened = verify_and_decrypt(sealed.first, sealed.second, nullptr, nonce, key);
    expect(opened == plain, "chacha open");

    const Bytes derived = hkdf("sha512", {}, key, bytes_from_str("info"), 32);
    expect(derived.size() == 32, "hkdf");

    Credentials cred("id", Bytes{1, 2}, "pair", Bytes(32, 3), key);
    const Bytes enc = cred.encrypt(plain);
    expect(!enc.empty(), "cred encrypt");
    Credentials cred2("id", Bytes{1, 2}, "pair", Bytes(32, 3), key);
    expect(cred2.decrypt(enc) == plain, "cred decrypt roundtrip");

    const Bytes audio(1416, 0xc4);
    const Bytes aad{1, 2, 3, 4, 5, 6, 7, 8};
    Bytes packet;
    for (uint64_t audio_nonce : {140ULL, 141ULL, 65536ULL}) {
        const Bytes explicit_nonce = pack_u64_le(audio_nonce);
        auto [cipher, tag] = encrypt_and_seal(audio, &aad, explicit_nonce, key);
        bytes_append(cipher, tag);
        bytes_append(cipher, explicit_nonce);
        expect(cred.encrypt_audio(audio, aad, audio_nonce, packet) && packet == cipher,
               "reused audio cipher matches one-shot encryption");
    }

    const Bytes new_key(32, 0x62);
    cred.set_write_key(new_key);
    auto [new_cipher, new_tag] = encrypt_and_seal(audio, nullptr, pack_u64_le(145), new_key);
    bytes_append(new_cipher, new_tag);
    bytes_append(new_cipher, pack_u64_le(145));
    expect(cred.encrypt_audio(audio, {}, 145, packet) && packet == new_cipher,
           "audio cipher reinitializes after a key change");

    const Bytes shk(32, 0x55);
    const Bytes plist = bplist_create_setup_ap2_2(6000, shk, 42, 11025, 88200);
    expect(plist.size() > 8 && bytes_as_string(bytes_left(plist, 8)) == "bplist00", "bplist create");

    const std::string hex = bytes_to_hex(Bytes{0xde, 0xad});
    expect(hex == "dead", "hex encode");
    expect(hex_to_bytes("dead") == Bytes{0xde, 0xad}, "hex decode");

    if (fails) {
        std::fprintf(stderr, "%d failures\n", fails);
        return 1;
    }
    std::printf("all crypto/homekit smoke checks passed\n");
    return 0;
}
