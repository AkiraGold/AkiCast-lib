#include "akicast.h"
#include "pcm_ring.hpp"

#include <array>
#include <cstdio>

#define CHECK(expr) do { if (!(expr)) { std::fprintf(stderr, "FAIL: %s\n", #expr); return 1; } } while (0)

int main()
{
    constexpr size_t channels = 2;
    constexpr size_t capacity = 4;
    const std::array<int16_t, 6> pcm{1, -1, 2, -2, 3, -3};
    std::array<int16_t, capacity * channels> ring{};
    std::array<int16_t, 6> out{};

    CHECK(akicast::copy_pcm_ring(ring.data(), 3, pcm.data(), 0, 3, capacity, channels, true) == 2);
    CHECK(ring[6] == 1 && ring[7] == -1);
    CHECK(ring[4] == 0 && ring[5] == 0);
    CHECK(akicast::copy_pcm_ring(out.data(), 0, ring.data(), 3, 3, capacity, channels, false) == 2);
    CHECK(out == pcm);
    CHECK(akicast::copy_pcm_ring(ring.data(), 1, pcm.data(), 0, 3, capacity, channels, true) == 0);
    CHECK(akicast::copy_pcm_ring(out.data(), 0, ring.data(), 1, 3, capacity, channels, false) == 0);
    CHECK(out == pcm);

    akicast_stats stats{};
    CHECK(akicast_get_stats(nullptr, &stats) == -1);
    akicast_ctx *ctx = akicast_create(nullptr);
    CHECK(ctx != nullptr);
    const int16_t sample[] = {1, -1};
    CHECK(akicast_push_pcm_rate(ctx, sample, 1, 44100) == -2);
    CHECK(akicast_push_pcm_rate(ctx, sample, 1, 0) == -4);
    const int status = akicast_get_stats(ctx, &stats);
    akicast_destroy(ctx);
    CHECK(status == 0 && stats.queue_capacity_frames == 44100 && stats.queued_frames == 0);
    CHECK(stats.frames_accepted == 0 && stats.frames_dropped == 0 && stats.underruns == 0);

    CHECK(akicast_resampler_create(7999) == nullptr);
    akicast_resampler *resampler = akicast_resampler_create(48000);
    CHECK(resampler != nullptr);
    std::array<float, 480 * channels> float_input{};
    float_input.fill(0.25f);
    const float *float_output = nullptr;
    size_t output_frames = 0;
    size_t total_output_frames = 0;
    for (int block = 0; block < 100; ++block) {
        CHECK(akicast_resampler_process_f32(resampler, float_input.data(), 480,
                                            &float_output, &output_frames) == 0);
        CHECK(float_output != nullptr && output_frames > 0);
        total_output_frames += output_frames;
        for (size_t i = 0; i < output_frames * channels; ++i)
            CHECK(float_output[i] >= 0.24999f && float_output[i] <= 0.25001f);
    }
    CHECK(total_output_frames >= 44098 && total_output_frames <= 44101);
    akicast_resampler_destroy(resampler);

    std::puts("all PCM ring checks passed");
}
