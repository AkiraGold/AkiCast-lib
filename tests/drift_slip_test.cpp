#include "../src/drift_slip.hpp"

#include <cmath>
#include <cstdio>
#include <vector>

using namespace akicast;

#define CHECK(expr) \
    do { \
        if (!(expr)) { \
            std::fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #expr); \
            return 1; \
        } \
    } while (0)

int main()
{
    constexpr size_t kFrames = 352;
    constexpr double kStep = 2.0 * 3.14159265358979323846 * 15000.0 / 44100.0;
    const SincKernel kernel(1.0, 32);
    const size_t behind = kernel.half() - 1;

    for (int direction : {-1, 1}) {
        for (uint32_t packets : {1u, 4u, 16u}) {
            DriftSlip slip;
            CHECK(!slip.active());
            size_t read = 1000;
            size_t sent = 0;
            double worst = 0.0;
            /* Two slips in a row: the second must continue exactly where the first one ended. */
            for (int round = 0; round < 2; ++round) {
                const size_t start = read;
                slip.begin(direction, packets, kFrames);
                for (uint32_t p = 0; p < packets; ++p) {
                    CHECK(slip.active());
                    const size_t take = slip.take();
                    CHECK(take >= kFrames - 1 && take <= kFrames + 1);
                    std::vector<float> window((take + kernel.taps() - 1) * 2); /* exact size: ASan checks the bounds */
                    for (size_t i = 0; i < window.size() / 2; ++i) {
                        window[i * 2] = static_cast<float>(0.5 * std::sin(kStep * static_cast<double>(read - behind + i)));
                        window[i * 2 + 1] = -window[i * 2];
                    }
                    std::vector<float> out(kFrames * 2);
                    slip.render(kernel, window.data(), out.data());
                    read += take;
                    const double total = static_cast<double>(packets) * kFrames;
                    for (size_t i = 0; i < kFrames; ++i) {
                        const double at = static_cast<double>(start) +
                                          static_cast<double>(p * kFrames + i) * (total + direction) / total;
                        worst = std::fmax(worst, std::fabs(out[i * 2] - 0.5 * std::sin(kStep * at)));
                        CHECK(out[i * 2 + 1] == -out[i * 2]);
                    }
                    sent += kFrames;
                }
                CHECK(!slip.active());
                CHECK(read - start == packets * kFrames + static_cast<size_t>(static_cast<std::ptrdiff_t>(direction)));
            }
            std::printf("slip %+d over %2u packets: worst error %.0f dB\n", direction, packets,
                        20.0 * std::log10(worst / 0.5));
            CHECK(worst < 0.5 * 2e-5);
            CHECK(sent == 2 * packets * kFrames);
        }
    }
    std::puts("all drift slip checks passed");
    return 0;
}
