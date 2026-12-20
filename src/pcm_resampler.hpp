#pragma once

#include "sinc_kernel.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <vector>

namespace akicast {

/* Streaming stereo rate conversion: flat to 20 kHz at 44.1 kHz, under 1 ms of delay.
 * Equal rates are copied bit for bit. */
class FloatResampler {
public:
    bool process(const float *input, size_t frames, uint32_t input_rate, uint32_t output_rate,
                 std::vector<float> &output)
    {
        output.clear();
        if (!input || frames == 0 || input_rate < 8000 || input_rate > 192000 ||
            output_rate < 8000 || output_rate > 192000 ||
            frames > std::numeric_limits<size_t>::max() / 2 || frames > output.max_size() / 2)
            return false;

        if (input_rate == output_rate) {
            reset();
            output.assign(input, input + frames * 2);
            return true;
        }
        if (!kernel_ || input_rate_ != input_rate || output_rate_ != output_rate) {
            reset();
            /* The filter spans a fixed time, so it needs more input frames when reducing the rate. */
            const double cutoff = std::min(1.0, static_cast<double>(output_rate) / input_rate);
            kernel_.emplace(cutoff, static_cast<size_t>(std::ceil(kHalfWidth / cutoff)));
            pending_.assign((kernel_->half() - 1) * 2, 0.0f);
            input_rate_ = input_rate;
            output_rate_ = output_rate;
        }

        if (frames * 2 > pending_.max_size() - pending_.size())
            return false;
        pending_.insert(pending_.end(), input, input + frames * 2);

        const size_t available = pending_.size() / 2;
        size_t first = 0;
        output.reserve((static_cast<size_t>(static_cast<double>(frames) * output_rate / input_rate) + 2) * 2);
        while (first + kernel_->taps() <= available) {
            float sample[2];
            kernel_->interpolate(&pending_[first * 2], static_cast<double>(phase_) / output_rate, sample);
            output.insert(output.end(), sample, sample + 2);
            /* Integer phase: the ratio stays exact however long the stream runs. */
            phase_ += input_rate;
            first += phase_ / output_rate;
            phase_ %= output_rate;
        }
        /* One step (at most 24 frames) is shorter than the filter, so first never passes available. */
        pending_.erase(pending_.begin(), pending_.begin() + static_cast<std::ptrdiff_t>(first * 2));
        return true;
    }

    void reset()
    {
        kernel_.reset();
        input_rate_ = 0;
        output_rate_ = 0;
        phase_ = 0;
        pending_.clear();
    }

private:
    static constexpr double kHalfWidth = 36.0; /* frames at the lower of the two rates */

    std::optional<SincKernel> kernel_;
    uint32_t input_rate_ = 0;
    uint32_t output_rate_ = 0;
    uint32_t phase_ = 0; /* numerator over output_rate_ */
    std::vector<float> pending_;
};

}
