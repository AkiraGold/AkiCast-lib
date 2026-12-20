#ifndef AKICAST_H
#define AKICAST_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#if defined(_WIN32) && defined(AKICAST_BUILD_SHARED)
#  ifdef AKICAST_EXPORTS
#    define AKICAST_API __declspec(dllexport)
#  else
#    define AKICAST_API __declspec(dllimport)
#  endif
#else
#  define AKICAST_API
#endif

typedef struct akicast_ctx akicast_ctx;
typedef struct akicast_resampler akicast_resampler;

typedef enum akicast_event {
    AKICAST_EVENT_CONNECTED = 1,
    AKICAST_EVENT_DISCONNECTED = 2,
    AKICAST_EVENT_PAIRING_REQUIRED = 3,
    AKICAST_EVENT_ERROR = 4
} akicast_event;

typedef void (*akicast_event_fn)(akicast_ctx *ctx, akicast_event event,
                                 int code, const char *message, void *user);

typedef struct akicast_device {
    char id[32];    /* device ID (MAC without colons when known, otherwise may be the IP) */
    char name[128]; /* friendly name, UTF-8 */
    char host[64];  /* IPv4 address */
    uint16_t port;
    char model[64]; /* may be empty */
} akicast_device;

typedef void (*akicast_discover_fn)(const akicast_device *device, void *user);

typedef struct akicast_config {
    uint32_t sample_rate;     /* stream Hz: 44100 (default) or 48000 */
    uint16_t channels;        /* currently only 2 */
    uint16_t bits_per_sample; /* stream depth: 16 (default, also 0) or 24 */
    void *user;
    akicast_event_fn on_event;
    uint32_t connect_timeout_ms; /* whole akicast_connect budget; 0 = default (30000) */
} akicast_config;

typedef struct akicast_stats {
    uint64_t frames_accepted;
    uint64_t frames_dropped; /* rejected when the PCM queue is full */
    uint64_t underruns;      /* silence packets after startup */
    uint32_t queued_frames;
    uint32_t queue_capacity_frames;
} akicast_stats;

AKICAST_API void akicast_config_init(akicast_config *cfg);

AKICAST_API akicast_ctx *akicast_create(const akicast_config *cfg);
AKICAST_API void akicast_destroy(akicast_ctx *ctx);

/** Changes the stream format for the next akicast_connect: 44100 or 48000 Hz, 16 or 24 bits.
 * Returns 0, -1 for a NULL context, -2 while connecting or connected, -4 for an unsupported format.
 * Receivers advertise only 44100/16 for this stream type; others may be refused or play imperfectly. */
AKICAST_API int akicast_set_format(akicast_ctx *ctx, uint32_t sample_rate, uint16_t bits_per_sample);
/** Configured stream format; either output may be NULL. */
AKICAST_API void akicast_get_format(const akicast_ctx *ctx, uint32_t *sample_rate,
                                    uint16_t *bits_per_sample);

/** Blocks until playing (0) or failure (<0), bounded by connect_timeout_ms; host must resolve to IPv4. */
AKICAST_API int akicast_connect(akicast_ctx *ctx, const char *host, uint16_t port);

/** Aborts a blocked akicast_connect; akicast_destroy only after it returns. */
AKICAST_API void akicast_disconnect(akicast_ctx *ctx);

/** Interleaved stereo s16le PCM at the stream sample rate. frames = samples/channel. Rate is not inferred. */
AKICAST_API int akicast_push_pcm(akicast_ctx *ctx, const int16_t *interleaved,
                                 size_t frames);

/** Interleaved stereo float PCM (-1..1, clipped outside) at input_sample_rate, resampled to the stream
 * sample rate. Needed for real 24-bit output; rounding to the stream depth happens once, when the packet
 * is encoded. Supports input rates from 8000 to 192000 Hz. Returns output frames accepted, 0 if more
 * input is needed to produce a frame, -4 for an unsupported rate, -5 on allocation failure, or another
 * <0 error. The supplied rate must match the PCM. */
AKICAST_API int akicast_push_f32_rate(akicast_ctx *ctx, const float *interleaved,
                                      size_t frames, uint32_t input_sample_rate);

/** Creates a per-stream float resampler for stereo interleaved PCM. Supports rates from 8000 to 192000 Hz;
 * equal rates pass through untouched. Returns NULL for an unsupported rate or allocation failure. */
AKICAST_API akicast_resampler *akicast_resampler_create_to(uint32_t input_sample_rate,
                                                           uint32_t output_sample_rate);
AKICAST_API void akicast_resampler_destroy(akicast_resampler *resampler);

/** Converts stereo interleaved normalized float PCM to the output rate while preserving phase across calls.
 * On success returns 0 and sets output/output_frames. The output is borrowed and remains valid only
 * until the next call or destroy. Returns -1 for invalid arguments or -5 on allocation failure. */
AKICAST_API int akicast_resampler_process_f32(akicast_resampler *resampler,
                                               const float *interleaved, size_t frames,
                                               const float **output, size_t *output_frames);

/** Counters are lifetime totals; frame counts are at the stream sample rate. Returns 0, or -1 for NULL arguments. */
AKICAST_API int akicast_get_stats(const akicast_ctx *ctx, akicast_stats *out);

/** Clamped to 0–100 and queued for the current or next connection. */
AKICAST_API void akicast_set_volume(akicast_ctx *ctx, int volume_0_100);
/** Nonblocking. Returns receiver-reported volume (0–100), or -1 if unknown. */
AKICAST_API int akicast_get_volume(const akicast_ctx *ctx);

/** Fixed latency in milliseconds (clamped ~32–2000). Disables auto. Applied live (~0.25 s after the last
 * change, so a slider settles first); the receiver re-buffers once when it lands. */
AKICAST_API void akicast_set_latency_ms(akicast_ctx *ctx, uint32_t latency_ms);
/** Auto: starts at ~100 ms and holds. Steps up only after sustained real underruns/retransmit misses
 * (silence never counts), and only during silence or the next connect. */
AKICAST_API void akicast_set_latency_auto(akicast_ctx *ctx);
/** Effective latency in ms currently in use. */
AKICAST_API uint32_t akicast_get_latency_ms(const akicast_ctx *ctx);

AKICAST_API int akicast_is_connected(const akicast_ctx *ctx);

/** Blocking IPv4 mDNS scan (_airplay._tcp and _raop._tcp); timeout_ms capped at 60000, zero returns immediately.
 * Callbacks run on the calling thread; device pointer valid only during the callback (on_device may be NULL to count).
 * Returns the number of results, or <0 on failure. */
AKICAST_API int akicast_discover(uint32_t timeout_ms, akicast_discover_fn on_device, void *user);

AKICAST_API const char *akicast_version(void);

#ifdef __cplusplus
}
#endif

#endif
