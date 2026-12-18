#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <type_traits>
#include <vector>

namespace akicast {

template <typename Sample>
class StreamingResampler {
public:
    bool process(const Sample *input, size_t frames, uint32_t input_rate, uint32_t output_rate,
                 std::vector<Sample> &output)
    {
        output.clear();
        if (!input || frames == 0 || input_rate < 8000 || input_rate > 192000 ||
            output_rate < 8000 || output_rate > 192000 ||
            frames > std::numeric_limits<size_t>::max() / 2 || frames > output.max_size() / 2)
            return false;

        if (input_rate_ != input_rate || output_rate_ != output_rate) {
            reset();
            input_rate_ = input_rate;
            output_rate_ = output_rate;
        }

        if (input_rate == output_rate) {
            output.assign(input, input + frames * 2);
            return true;
        }

        if (frames * 2 > pending_.max_size() - pending_.size())
            return false;
        pending_.insert(pending_.end(), input, input + frames * 2);

        const size_t pending_frames = pending_.size() / 2;
        const double step = static_cast<double>(input_rate) / output_rate;
        output.reserve(frames * 2);
        while (position_ + 1.0 < pending_frames) {
            const size_t index = static_cast<size_t>(position_);
            const double fraction = position_ - index;
            for (size_t channel = 0; channel < 2; ++channel) {
                const double a = pending_[index * 2 + channel];
                const double b = pending_[(index + 1) * 2 + channel];
                const double sample = a + (b - a) * fraction;
                if constexpr (std::is_same_v<Sample, int16_t>) {
                    const long rounded = std::lround(sample);
                    output.push_back(static_cast<int16_t>(std::clamp(rounded, -32768L, 32767L)));
                } else {
                    output.push_back(static_cast<Sample>(sample));
                }
            }
            position_ += step;
        }

        const size_t removable = std::min(static_cast<size_t>(position_), pending_frames - 1);
        if (removable > 0) {
            pending_.erase(pending_.begin(), pending_.begin() + removable * 2);
            position_ -= removable;
        }
        return true;
    }

    void reset()
    {
        input_rate_ = 0;
        output_rate_ = 0;
        position_ = 0.0;
        pending_.clear();
    }

private:
    uint32_t input_rate_ = 0;
    uint32_t output_rate_ = 0;
    double position_ = 0.0;
    std::vector<Sample> pending_;
};

using PcmResampler = StreamingResampler<int16_t>;
using FloatResampler = StreamingResampler<float>;

} // namespace akicast
