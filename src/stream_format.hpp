#pragma once

#include <cstddef>
#include <cstdint>

namespace akicast {

constexpr uint32_t kDefaultSampleRate = 44100;
constexpr uint16_t kDefaultBits = 16;
constexpr size_t kAlacFrames = 352; /* per packet, at every sample rate */

struct StreamFormat {
    uint32_t sample_rate = kDefaultSampleRate;
    uint16_t bits = kDefaultBits;

    bool supported() const
    {
        return (sample_rate == 44100 || sample_rate == 48000) && (bits == 16 || bits == 24);
    }
};

/* AirPlay audioFormat bit for stereo ALAC: 18 = 44.1/16, 19 = 44.1/24, 20 = 48/16, 21 = 48/24. */
constexpr uint32_t alac_format_flag(const StreamFormat &format)
{
    return 1U << (18 + (format.sample_rate == 48000 ? 2 : 0) + (format.bits == 24 ? 1 : 0));
}

}
