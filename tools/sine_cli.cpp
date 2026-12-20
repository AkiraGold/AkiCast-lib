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
                 "Usage: %s [--host HOST] [--port PORT] [--seconds N] [--hz F] [--latency auto|MS] "
                 "[--connect-timeout MS] [--volume 0-100] [--rate 44100|48000] [--bits 16|24]\n"
                 "  --latency auto   adapt from underruns/retransmits (default, starts ~100 ms)\n"
                 "  --latency MS     fixed latency in milliseconds (~32–2000)\n"
                 "Connects with a blocking AirPlay 2 handshake, then streams ALAC RTP.\n",
                 argv0);
}

int main(int argc, char **argv)
{
    const char *host = "127.0.0.1";
    uint16_t port = 7000;
    double seconds = 2.0;
    double hz = 440.0;
    bool latency_auto = true;
    uint32_t latency_ms = 0;
    int volume = -1;
    uint32_t connect_timeout_ms = 0;
    uint32_t sample_rate = 44100;
    uint16_t bits = 16;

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
        } else if (!std::strcmp(argv[i], "--rate") && i + 1 < argc) {
            sample_rate = static_cast<uint32_t>(std::strtoul(argv[++i], nullptr, 10));
        } else if (!std::strcmp(argv[i], "--bits") && i + 1 < argc) {
            bits = static_cast<uint16_t>(std::strtoul(argv[++i], nullptr, 10));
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
            const char *arg = argv[++i];
            if (!std::strcmp(arg, "auto")) {
                latency_auto = true;
            } else {
                char *end = nullptr;
                const unsigned long value = std::strtoul(arg, &end, 10);
                if (end == arg || *end || value == 0) {
                    usage(argv[0]);
                    return 2;
                }
                latency_auto = false;
                latency_ms = static_cast<uint32_t>(value);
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
    if (akicast_set_format(ctx, sample_rate, bits) != 0) {
        std::fprintf(stderr, "unsupported format %u Hz / %u-bit\n", sample_rate, bits);
        akicast_destroy(ctx);
        return 2;
    }

    if (latency_auto)
        akicast_set_latency_auto(ctx);
    else
        akicast_set_latency_ms(ctx, latency_ms);
    if (volume >= 0)
        akicast_set_volume(ctx, volume);

    if (akicast_connect(ctx, host, port) != 0) {
        std::fprintf(stderr, "akicast_connect failed\n");
        akicast_destroy(ctx);
        return 1;
    }

    std::printf("format: %u Hz / %u-bit\n", sample_rate, bits);
    std::printf("latency: %s (%u ms)\n", latency_auto ? "auto" : "fixed", akicast_get_latency_ms(ctx));

    constexpr int channels = 2;
    constexpr size_t chunk_frames = 352;
    std::vector<float> buf(chunk_frames * channels);

    const size_t total_frames = static_cast<size_t>(seconds * sample_rate);
    size_t sent = 0;
    double phase = 0.0;
    const double step = 2.0 * M_PI * hz / sample_rate;

    const auto start = std::chrono::steady_clock::now();
    while (sent < total_frames) {
        const size_t n = std::min(chunk_frames, total_frames - sent);
        for (size_t i = 0; i < n; ++i) {
            const float s = static_cast<float>(std::sin(phase) * 0.2);
            buf[i * 2] = s;
            buf[i * 2 + 1] = s;
            phase += step;
            if (phase > 2.0 * M_PI)
                phase -= 2.0 * M_PI;
        }

        const int got = akicast_push_f32_rate(ctx, buf.data(), n, sample_rate);
        if (got < 0) {
            std::fprintf(stderr, "akicast_push_f32_rate error %d after %zu frames\n", got, sent);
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
    std::printf("latency final: %u ms\n", akicast_get_latency_ms(ctx));
    const int reported_volume = akicast_get_volume(ctx);
    if (reported_volume >= 0)
        std::printf("receiver volume: %d/100\n", reported_volume);
    else
        std::puts("receiver volume unavailable");

    akicast_disconnect(ctx);
    akicast_destroy(ctx);
    return 0;
}
