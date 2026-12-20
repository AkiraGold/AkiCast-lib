#pragma once

#include "sinc_kernel.hpp"

#include <cstddef>
#include <cstdint>

namespace akicast {

/* Absorbs clock drift by reading one frame more or less than is sent, spread over several packets: over 16
 * packets the pitch moves by 0.02 %, which is inaudible. Positions are integers, so slips join seamlessly
 * and everything between them is an exact copy. */
class DriftSlip {
public:
    /* direction: +1 reads one extra frame (drains the buffer), -1 one less. */
    void begin(int direction, uint32_t packets, size_t packet_frames)
    {
        frames_ = packet_frames;
        out_ = static_cast<uint64_t>(packets) * packet_frames;
        in_ = out_ + static_cast<uint64_t>(static_cast<int64_t>(direction));
        done_ = 0;
    }
    void cancel() { out_ = 0; }
    bool active() const { return out_ != 0; }

    size_t take() const { return static_cast<size_t>((done_ + frames_) * in_ / out_ - done_ * in_ / out_); }

    /* window: starts kernel.half() - 1 frames before the read position, take() + kernel.taps() - 1 frames. */
    void render(const SincKernel &kernel, const float *window, float *out)
    {
        const uint64_t base = done_ * in_ / out_;
        for (size_t i = 0; i < frames_; ++i) {
            const uint64_t at = (done_ + i) * in_;
            kernel.interpolate(window + (at / out_ - base) * 2,
                               static_cast<double>(at % out_) / static_cast<double>(out_), out + i * 2);
        }
        done_ += frames_;
        if (done_ == out_)
            cancel();
    }

private:
    size_t frames_ = 0;
    uint64_t out_ = 0; /* output frames of the whole slip; 0 = idle */
    uint64_t in_ = 0;
    uint64_t done_ = 0;
};

}
