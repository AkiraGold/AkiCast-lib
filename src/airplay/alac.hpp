#pragma once

#include "bytes.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace akicast::airplay {

/* One uncompressed stereo ALAC frame. Rounds normalized float to the stream depth. */
inline void encode_alac_verbatim(const float *interleaved, size_t frames, uint16_t bits, Bytes &out)
{
    out.resize((55 + frames * 2 * bits + 3 + 7) / 8);
    uint8_t *p = out.data();
    uint64_t acc = 0;
    int pending = 0;
    const auto put = [&](uint32_t value, int count) {
        acc = (acc << count) | (static_cast<uint64_t>(value) & ((uint64_t{1} << count) - 1));
        pending += count;
        while (pending >= 8) {
            pending -= 8;
            *p++ = static_cast<uint8_t>(acc >> pending);
        }
    };

    put(1, 3);  /* channel pair element */
    put(0, 4);  /* instance */
    put(0, 12); /* unused */
    put(1, 1);  /* explicit frame count */
    put(0, 2);  /* no shifted-off bytes */
    put(1, 1);  /* verbatim samples */
    put(static_cast<uint32_t>(frames), 32);
    const float scale = static_cast<float>(1 << (bits - 1));
    const long max = (1L << (bits - 1)) - 1;
    for (size_t i = 0; i < frames * 2; ++i) {
        const float v = std::isfinite(interleaved[i]) ? std::clamp(interleaved[i], -1.0f, 1.0f) : 0.0f;
        put(static_cast<uint32_t>(std::min(std::lrint(v * scale), max)), bits);
    }
    put(7, 3); /* end */
    if (pending > 0)
        put(0, 8 - pending);
}

}
