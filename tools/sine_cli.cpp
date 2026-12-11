#include "akicast.h"

#include <chrono>
#include <cinttypes>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>
#include <vector>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

static void on_event(akicast_ctx *, akicast_event event, int code, const char *message, void *)
{
    const char *name = "unknown";
    switch (event) {
    case AKICAST_EVENT_CONNECTED:
        name = "connected";
        break;
    case AKICAST_EVENT_DISCONNECTED:
        name = "disconnected";
        break;
    case AKICAST_EVENT_PAIRING_REQUIRED:
        name = "pairing_required";
        break;
    case AKICAST_EVENT_ERROR:
        name = "error";
        break;
    }
    std::printf("[event] %s code=%d %s\n", name, code, message ? message : "");
}

static void usage(const char *argv0)
{
    std::fprintf(stderr,
                 "Usage: %s [--host HOST] [--port PORT] [--seconds N] [--hz F] [--latency MODE] [--connect-timeout MS] [--volume 0-100]\n"
                 "  MODE: normal|low|gaming|ultra|extreme|turbo\n"
                 "Connects with a blocking AirPlay 2 handshake, then streams ALAC RTP.\n",
                 argv0);
}

static int parse_latency(const char *s)
{
    if (!std::strcmp(s, "normal"))
        return AKICAST_LATENCY_NORMAL;
    if (!std::strcmp(s, "low"))
        return AKICAST_LATENCY_LOW;
    if (!std::strcmp(s, "gaming"))
        return AKICAST_LATENCY_GAMING;
    if (!std::strcmp(s, "ultra"))
        return AKICAST_LATENCY_GAMING_ULTRA;
    if (!std::strcmp(s, "extreme"))
        return AKICAST_LATENCY_GAMING_EXTREME;
    if (!std::strcmp(s, "turbo"))
        return AKICAST_LATENCY_GAMING_TURBO;
    return -1;
}

int main(int argc, char **argv)
{
    const char *host = "127.0.0.1";
    uint16_t port = 7000;
    double seconds = 2.0;
    double hz = 440.0;
    int latency = AKICAST_LATENCY_LOW;
    int volume = -1;
    uint32_t connect_timeout_ms = 0;

    for (int i = 1; i < argc; ++i) {
        if (!std::strcmp(argv[i], "--host") && i + 1 < argc) {
            host = argv[++i];
        } else if (!std::strcmp(argv[i], "--port") && i + 1 < argc) {
            port = static_cast<uint16_t>(std::atoi(argv[++i]));
        } else if (!std::strcmp(argv[i], "--seconds") && i + 1 < argc) {
            seconds = std::atof(argv[++i]);
        } else if (!std::strcmp(argv[i], "--hz") && i + 1 < argc) {
            hz = std::atof(argv[++i]);
        } else if (!std::strcmp(argv[i], "--connect-timeout") && i + 1 < argc) {
            connect_timeout_ms = static_cast<uint32_t>(std::strtoul(argv[++i], nullptr, 10));
        } else if (!std::strcmp(argv[i], "--volume") && i + 1 < argc) {
            char *end = nullptr;
            const char *arg = argv[++i];
            const long value = std::strtol(arg, &end, 10);
            if (end == arg || *end || value < 0 || value > 100) {
                usage(argv[0]);
                return 2;
            }
            volume = static_cast<int>(value);
        } else if (!std::strcmp(argv[i], "--latency") && i + 1 < argc) {
            latency = parse_latency(argv[++i]);
            if (latency < 0) {
                usage(argv[0]);
                return 2;
            }
        } else if (!std::strcmp(argv[i], "--help") || !std::strcmp(argv[i], "-h")) {
            usage(argv[0]);
            return 0;
        } else {
            usage(argv[0]);
            return 2;
        }
    }

    std::printf("akicast %s\n", akicast_version());

    akicast_config cfg;
    akicast_config_init(&cfg);
    cfg.on_event = on_event;
    cfg.connect_timeout_ms = connect_timeout_ms;

    akicast_ctx *ctx = akicast_create(&cfg);
    if (!ctx) {
        std::fprintf(stderr, "akicast_create failed\n");
        return 1;
    }

    akicast_set_latency_mode(ctx, latency);
    if (volume >= 0)
        akicast_set_volume(ctx, volume);

    if (akicast_connect(ctx, host, port) != 0) {
        std::fprintf(stderr, "akicast_connect failed\n");
        akicast_destroy(ctx);
        return 1;
    }

    constexpr int sample_rate = 44100;
    constexpr int channels = 2;
    constexpr size_t chunk_frames = 352;
    std::vector<int16_t> buf(chunk_frames * channels);

    const size_t total_frames = static_cast<size_t>(seconds * sample_rate);
    size_t sent = 0;
    double phase = 0.0;
    const double step = 2.0 * M_PI * hz / sample_rate;

    const auto start = std::chrono::steady_clock::now();
    while (sent < total_frames) {
        const size_t n = std::min(chunk_frames, total_frames - sent);
        for (size_t i = 0; i < n; ++i) {
            const int16_t s = static_cast<int16_t>(std::sin(phase) * 0.2 * 32767.0);
            buf[i * 2] = s;
            buf[i * 2 + 1] = s;
            phase += step;
            if (phase > 2.0 * M_PI)
                phase -= 2.0 * M_PI;
        }

        const int got = akicast_push_pcm(ctx, buf.data(), n);
        if (got < 0) {
            std::fprintf(stderr, "akicast_push_pcm error %d after %zu frames\n", got, sent);
            break;
        }
        sent += static_cast<size_t>(got);

        const auto due = start + std::chrono::duration_cast<std::chrono::steady_clock::duration>(
                                     std::chrono::duration<double>(static_cast<double>(sent) / sample_rate));
        std::this_thread::sleep_until(due);
    }

    const auto elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    std::printf("pushed %zu frames in %.2fs (connected=%d)\n", sent, elapsed, akicast_is_connected(ctx));
    akicast_stats stats{};
    if (akicast_get_stats(ctx, &stats) == 0)
        std::printf("queue: %" PRIu32 "/%" PRIu32 " frames, dropped: %" PRIu64 ", underruns: %" PRIu64 "\n",
                    stats.queued_frames, stats.queue_capacity_frames, stats.frames_dropped, stats.underruns);
    const int reported_volume = akicast_get_volume(ctx);
    if (reported_volume >= 0)
        std::printf("receiver volume: %d/100\n", reported_volume);
    else
        std::puts("receiver volume unavailable");

    akicast_disconnect(ctx);
    akicast_destroy(ctx);
    return 0;
}
