#pragma once

#include <cmath>
#include <cstddef>
#include <vector>

namespace akicast {

/* Kaiser-windowed sinc, tabulated per sub-sample phase. Stopband about -100 dB. */
class SincKernel {
public:
    /* cutoff: passband edge relative to the input Nyquist frequency (1 = all of it).
     * half: input frames needed on each side of the interpolated point. */
    SincKernel(double cutoff, size_t half) : half_(half), table_((kPhases + 1) * half * 2)
    {
        constexpr double kPi = 3.14159265358979323846;
        constexpr double kBeta = 10.06;
        const size_t taps = half * 2;
        for (size_t phase = 0; phase <= kPhases; ++phase) {
            float *row = &table_[phase * taps];
            std::vector<double> h(taps);
            double sum = 0.0;
            for (size_t i = 0; i < taps; ++i) {
                const double t = static_cast<double>(i) - static_cast<double>(half - 1) -
                                 static_cast<double>(phase) / kPhases;
                const double x = kPi * cutoff * t;
                const double edge = t / static_cast<double>(half);
                const double window = bessel_i0(kBeta * std::sqrt(std::fmax(0.0, 1.0 - edge * edge)));
                h[i] = (std::fabs(x) < 1e-9 ? 1.0 : std::sin(x) / x) * window;
                sum += h[i];
            }
            for (size_t i = 0; i < taps; ++i)
                row[i] = static_cast<float>(h[i] / sum);
        }
    }

    size_t half() const { return half_; }
    size_t taps() const { return half_ * 2; }

    /* window: taps() stereo frames, with the point lying fraction (0..1) after frame half() - 1. */
    void interpolate(const float *window, double fraction, float *out) const
    {
        const double at = fraction * kPhases;
        const size_t phase = static_cast<size_t>(at);
        const float blend = static_cast<float>(at - static_cast<double>(phase));
        const float *a = &table_[phase * taps()];
        const float *b = phase < kPhases ? a + taps() : a;
        float left = 0.0f;
        float right = 0.0f;
        for (size_t i = 0; i < taps(); ++i) {
            const float h = a[i] + (b[i] - a[i]) * blend;
            left += window[i * 2] * h;
            right += window[i * 2 + 1] * h;
        }
        out[0] = left;
        out[1] = right;
    }

private:
    static constexpr size_t kPhases = 512;

    static double bessel_i0(double x)
    {
        double term = 1.0;
        double sum = 1.0;
        for (int k = 1; term > sum * 1e-12; ++k) {
            term *= (x / (2.0 * k)) * (x / (2.0 * k));
            sum += term;
        }
        return sum;
    }

    size_t half_;
    std::vector<float> table_;
};

}
