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

typedef enum akicast_event {
    AKICAST_EVENT_CONNECTED = 1,
    AKICAST_EVENT_DISCONNECTED = 2,
    AKICAST_EVENT_PAIRING_REQUIRED = 3,
    AKICAST_EVENT_ERROR = 4
} akicast_event;

typedef enum akicast_latency_mode {
    AKICAST_LATENCY_NORMAL = 0,       /* ~2000 ms */
    AKICAST_LATENCY_LOW = 1,          /* ~250 ms */
    AKICAST_LATENCY_GAMING = 2,       /* ~100 ms */
    AKICAST_LATENCY_GAMING_ULTRA = 3, /* ~68 ms */
    AKICAST_LATENCY_GAMING_EXTREME = 4, /* ~59 ms */
    AKICAST_LATENCY_GAMING_TURBO = 5  /* ~54 ms experimental */
} akicast_latency_mode;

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
    uint32_t sample_rate;   /* Hz; currently only 44100 */
    uint16_t channels;      /* currently only 2 */
    void *user;
    akicast_event_fn on_event;
    uint32_t connect_timeout_ms; /* whole akicast_connect budget; 0 = default (30000) */
} akicast_config;

typedef struct akicast_stats {
    uint64_t frames_accepted;
    uint64_t frames_dropped; /* frames rejected because the PCM queue was full */
    uint64_t underruns;      /* packets filled with silence after startup */
    uint32_t queued_frames;
    uint32_t queue_capacity_frames;
} akicast_stats;

AKICAST_API void akicast_config_init(akicast_config *cfg);

AKICAST_API akicast_ctx *akicast_create(const akicast_config *cfg);
AKICAST_API void akicast_destroy(akicast_ctx *ctx);

/** Blocking handshake. 0 = playing, negative = error. */
AKICAST_API int akicast_connect(akicast_ctx *ctx, const char *host, uint16_t port);

AKICAST_API void akicast_disconnect(akicast_ctx *ctx);

/** Interleaved s16le PCM. frames = samples/channel. Returns frames accepted, or <0. */
AKICAST_API int akicast_push_pcm(akicast_ctx *ctx, const int16_t *interleaved,
                                 size_t frames);

/** Counters accumulate over the context's lifetime. Returns 0, or -1 for NULL arguments. */
AKICAST_API int akicast_get_stats(const akicast_ctx *ctx, akicast_stats *out);

/** Queue a volume change for the current or next connection. Values are clamped to 0–100. */
AKICAST_API void akicast_set_volume(akicast_ctx *ctx, int volume_0_100);
/** Latest receiver-reported volume (0–100), or -1 if not available. Does not block. */
AKICAST_API int akicast_get_volume(const akicast_ctx *ctx);
AKICAST_API void akicast_set_latency_mode(akicast_ctx *ctx, int mode);

AKICAST_API int akicast_is_connected(const akicast_ctx *ctx);

/**
 * Blocking IPv4 mDNS scan (_airplay._tcp and _raop._tcp).
 * timeout_ms is capped at 60000; zero returns immediately.
 * Callbacks run on the calling thread after scanning. The device pointer is
 * valid only during the callback. on_device may be NULL to count devices.
 * Returns the number of results, or <0 on failure.
 */
AKICAST_API int akicast_discover(uint32_t timeout_ms, akicast_discover_fn on_device, void *user);

AKICAST_API const char *akicast_version(void);

#ifdef __cplusplus
}
#endif

#endif /* AKICAST_H */
