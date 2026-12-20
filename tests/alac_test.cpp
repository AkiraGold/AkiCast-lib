#include "airplay/alac.hpp"
#include "homekit/bplist.hpp"
#include "stream_format.hpp"

#include <cstdint>
#include <cstdio>
#include <limits>
#include <string>
#include <vector>

#define CHECK(expr) do { if (!(expr)) { std::fprintf(stderr, "FAIL: %s\n", #expr); return 1; } } while (0)

namespace {

struct BitReader {
    const akicast::Bytes &data;
    size_t bit = 0;

    uint32_t get(int count)
    {
        uint32_t value = 0;
        for (int i = 0; i < count; ++i, ++bit)
            value = (value << 1) | ((data[bit >> 3] >> (7 - (bit & 7))) & 1U);
        return value;
    }
};

int32_t sign_extend(uint32_t value, int bits)
{
    return static_cast<int32_t>(value << (32 - bits)) >> (32 - bits);
}

int check_depth(uint16_t bits)
{
    constexpr size_t frames = akicast::kAlacFrames;
    const int32_t max = (1 << (bits - 1)) - 1;
    std::vector<int32_t> expected(frames * 2);
    std::vector<float> input(frames * 2);
    uint32_t seed = 1;
    for (size_t i = 0; i < input.size(); ++i) {
        seed = seed * 1664525U + 1013904223U;
        expected[i] = sign_extend(seed >> (32 - bits), bits);
        input[i] = static_cast<float>(expected[i]) / static_cast<float>(1 << (bits - 1));
    }
    input[0] = 1.5f;
    expected[0] = max;
    input[1] = -1.5f;
    expected[1] = -max - 1;
    input[2] = std::numeric_limits<float>::quiet_NaN();
    expected[2] = 0;

    akicast::Bytes out;
    akicast::airplay::encode_alac_verbatim(input.data(), frames, bits, out);
    CHECK(out.size() == (55 + frames * 2 * bits + 3 + 7) / 8);

    BitReader reader{out};
    CHECK(reader.get(3) == 1);
    CHECK(reader.get(16) == 0);
    CHECK(reader.get(1) == 1);
    CHECK(reader.get(2) == 0);
    CHECK(reader.get(1) == 1);
    CHECK(reader.get(32) == frames);
    for (int32_t want : expected)
        CHECK(sign_extend(reader.get(bits), bits) == want);
    CHECK(reader.get(3) == 7);
    return 0;
}

}

int main()
{
    if (check_depth(16) || check_depth(24))
        return 1;

    using akicast::StreamFormat;
    CHECK(akicast::alac_format_flag(StreamFormat{44100, 16}) == 0x40000);
    CHECK(akicast::alac_format_flag(StreamFormat{44100, 24}) == 0x80000);
    CHECK(akicast::alac_format_flag(StreamFormat{48000, 16}) == 0x100000);
    CHECK(akicast::alac_format_flag(StreamFormat{48000, 24}) == 0x200000);
    CHECK(StreamFormat{}.supported());
    CHECK(!(StreamFormat{96000, 24}.supported()));
    CHECK(!(StreamFormat{48000, 20}.supported()));

    const akicast::Bytes shk(32, 7);
    const auto base = akicast::homekit::bplist_create_setup_ap2_2(6000, shk, 42, 4410, 4410);
    const auto high = akicast::homekit::bplist_create_setup_ap2_2(6000, shk, 42, 4800, 4800, {48000, 24});
    CHECK(base != high);

    std::puts("all ALAC checks passed");
    return 0;
}
