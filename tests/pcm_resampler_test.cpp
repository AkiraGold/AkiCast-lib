#include "pcm_resampler.hpp"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <vector>

#define CHECK(expr) do { if (!(expr)) { std::fprintf(stderr, "FAIL: %s (line %d)\n", #expr, __LINE__); return 1; } } while (0)

namespace {

constexpr double kTwoPi = 2.0 * 3.14159265358979323846;

struct Tone {
    double level_db = -200.0; /* at the requested frequency */
    double residual_db = 0.0; /* everything else, relative to the input tone */
    size_t frames = 0;
};

/* Converts one second of a full-scale tone in uneven blocks and measures what comes out. */
Tone measure(double hz, uint32_t from, uint32_t to)
{
    akicast::FloatResampler resampler;
    std::vector<float> all;
    std::vector<float> input;
    std::vector<float> output;
    size_t n = 0;
    for (size_t block = 441; n < from; block = block == 441 ? 480 : 441) {
        input.resize(block * 2);
        for (size_t i = 0; i < block; ++i, ++n)
            input[i * 2] = input[i * 2 + 1] = static_cast<float>(std::sin(kTwoPi * hz * n / from));
        if (!resampler.process(input.data(), block, from, to, output))
            return {};
        all.insert(all.end(), output.begin(), output.end());
    }
    Tone tone;
    tone.frames = all.size() / 2;
    const size_t skip = to / 100;
    /* Least-squares fit of the tone: exact even for a partial last cycle. */
    double re = 0.0;
    double im = 0.0;
    double cc = 0.0;
    double ss = 0.0;
    double cs = 0.0;
    double power = 0.0;
    const size_t count = tone.frames - 2 * skip;
    for (size_t i = 0; i < count; ++i) {
        const double v = all[(i + skip) * 2];
        const double c = std::cos(kTwoPi * hz * (i + skip) / to);
        const double s = std::sin(kTwoPi * hz * (i + skip) / to);
        re += v * c;
        im += v * s;
        cc += c * c;
        ss += s * s;
        cs += c * s;
    }
    const double a = (re * ss - im * cs) / (cc * ss - cs * cs);
    const double b = (im * cc - re * cs) / (cc * ss - cs * cs);
    for (size_t i = 0; i < count; ++i) {
        const double w = kTwoPi * hz * (i + skip) / to;
        const double v = all[(i + skip) * 2] - a * std::cos(w) - b * std::sin(w);
        power += v * v;
    }
    tone.level_db = 10.0 * std::log10(a * a + b * b + 1e-20);
    tone.residual_db = 10.0 * std::log10(power / count * 2.0 + 1e-20);
    return tone;
}

}

int main()
{
    const uint32_t pairs[][2] = {{48000, 44100}, {44100, 48000}, {96000, 44100}, {192000, 48000},
                                 {32000, 44100}, {44056, 48000},
                                 {88200, 44100}, {88200, 48000}, {96000, 48000}, {176400, 44100},
                                 {176400, 48000}, {192000, 44100}};
    for (const auto &pair : pairs) {
        for (double hz : {50.0, 1000.0, 10000.0, 15000.0, 19000.0}) {
            if (hz > pair[0] * 0.43)
                continue;
            const Tone tone = measure(hz, pair[0], pair[1]);
            std::printf("%u -> %u, %5.0f Hz: level %+.3f dB, residual %.0f dB\n", pair[0], pair[1], hz,
                        tone.level_db, tone.residual_db);
            CHECK(std::fabs(tone.level_db) < 0.01);
            CHECK(tone.residual_db < -95.0);
            CHECK(std::fabs(static_cast<double>(tone.frames) - pair[1]) < pair[1] / 60.0);
        }
    }
    /* Nothing folds back into the audible band. */
    CHECK(measure(30000.0, 96000, 44100).level_db < -95.0);
    CHECK(measure(30000.0, 96000, 44100).residual_db < -95.0);

    akicast::FloatResampler resampler;
    std::vector<float> output;
    const std::vector<float> flat(480 * 2, 0.25f);
    for (int block = 0; block < 10; ++block) {
        CHECK(resampler.process(flat.data(), 480, 48000, 44100, output));
        if (block > 0)
            for (float sample : output)
                CHECK(std::fabs(sample - 0.25f) < 1e-6f);
    }

    const std::vector<float> unchanged{0.1f, -0.1f, 0.2f, -0.2f, 1.5f, -1.5f};
    CHECK(resampler.process(unchanged.data(), 3, 48000, 48000, output));
    CHECK(output == unchanged);
    CHECK(!resampler.process(unchanged.data(), 3, 0, 44100, output));
    CHECK(!resampler.process(unchanged.data(), 3, 44100, 192001, output));

    std::puts("all PCM resampler checks passed");
    return 0;
}
