#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace akicast {

template <typename Sample>
inline size_t copy_pcm_ring(Sample *dst, size_t dst_frame, const Sample *src,
                            size_t src_frame, size_t frames, size_t capacity,
                            size_t channels, bool writing)
{
    const size_t cursor = writing ? dst_frame : src_frame;
    const size_t first = std::min(frames, capacity - cursor);
    const size_t frame_bytes = channels * sizeof(Sample);
    std::memcpy(dst + dst_frame * channels, src + src_frame * channels, first * frame_bytes);
    if (first < frames) {
        if (writing)
            std::memcpy(dst, src + (src_frame + first) * channels, (frames - first) * frame_bytes);
        else
            std::memcpy(dst + (dst_frame + first) * channels, src, (frames - first) * frame_bytes);
    }
    return (cursor + frames) % capacity;
}

}
