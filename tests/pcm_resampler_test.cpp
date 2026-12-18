#include "pcm_resampler.hpp"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <vector>

#define CHECK(expr) do { if (!(expr)) { std::fprintf(stderr, "FAIL: %s\n", #expr); return 1; } } while (0)

int main()
{
    akicast::PcmResampler resampler;
    std::vector<int16_t> input(480 * 2);
    std::vector<int16_t> output;
    size_t output_frames = 0;
    size_t positive_crossings = 0;
    int16_t previous = 0;
    bool have_previous = false;
    uint64_t input_frame = 0;

    for (int block = 0; block < 100; ++block) {
        for (size_t frame = 0; frame < 480; ++frame, ++input_frame) {
            const double angle = 2.0 * 3.14159265358979323846 * 1000.0 * input_frame / 48000.0;
            const auto sample = static_cast<int16_t>(std::sin(angle) * 20000.0);
            input[frame * 2] = sample;
            input[frame * 2 + 1] = sample;
        }
        CHECK(resampler.process(input.data(), 480, 48000, 44100, output));
        output_frames += output.size() / 2;
        for (size_t frame = 0; frame < output.size() / 2; ++frame) {
            const int16_t sample = output[frame * 2];
            if (have_previous && previous <= 0 && sample > 0)
                ++positive_crossings;
            previous = sample;
            have_previous = true;
        }
    }
    CHECK(output_frames >= 44098 && output_frames <= 44101);
    CHECK(positive_crossings >= 999 && positive_crossings <= 1001);

    resampler.reset();
    output_frames = 0;
    for (int block = 0; block < 100; ++block) {
        for (size_t frame = 0; frame < 320; ++frame) {
            input[frame * 2] = 1200;
            input[frame * 2 + 1] = 1200;
        }
        CHECK(resampler.process(input.data(), 320, 32000, 44100, output));
        output_frames += output.size() / 2;
        for (int16_t sample : output)
            CHECK(sample == 1200);
    }
    CHECK(output_frames >= 44098 && output_frames <= 44101);

    const std::vector<int16_t> unchanged{1, -1, 200, -200, 300, -300};
    CHECK(resampler.process(unchanged.data(), 3, 44100, 44100, output));
    CHECK(output == unchanged);
    CHECK(!resampler.process(unchanged.data(), 3, 0, 44100, output));
    CHECK(!resampler.process(unchanged.data(), 3, 44100, 192001, output));

    akicast::FloatResampler float_resampler;
    std::vector<float> float_input(480 * 2);
    std::vector<float> float_output;
    size_t float_output_frames = 0;
    positive_crossings = 0;
    float previous_float = 0.0f;
    have_previous = false;
    input_frame = 0;
    for (int block = 0; block < 100; ++block) {
        for (size_t frame = 0; frame < 480; ++frame, ++input_frame) {
            const double angle = 2.0 * 3.14159265358979323846 * 1000.0 * input_frame / 48000.0;
            const float sample = static_cast<float>(std::sin(angle) * 0.75);
            float_input[frame * 2] = sample;
            float_input[frame * 2 + 1] = sample;
        }
        CHECK(float_resampler.process(float_input.data(), 480, 48000, 44100, float_output));
        float_output_frames += float_output.size() / 2;
        for (size_t frame = 0; frame < float_output.size() / 2; ++frame) {
            const float sample = float_output[frame * 2];
            if (have_previous && previous_float <= 0.0f && sample > 0.0f)
                ++positive_crossings;
            previous_float = sample;
            have_previous = true;
        }
    }
    CHECK(float_output_frames >= 44098 && float_output_frames <= 44101);
    CHECK(positive_crossings >= 999 && positive_crossings <= 1001);

    std::puts("all PCM resampler checks passed");
    return 0;
}
