#include "akicast.h"
#include "context.hpp"
#include "discovery/discover.hpp"

#include <algorithm>
#include <cstdio>
#include <new>
#include <vector>

void akicast_config_init(akicast_config *cfg)
{
    if (!cfg)
        return;
    cfg->sample_rate = akicast::kDefaultSampleRate;
    cfg->channels = akicast::kDefaultChannels;
    cfg->user = nullptr;
    cfg->on_event = nullptr;
    cfg->connect_timeout_ms = 0;
}

akicast_ctx *akicast_create(const akicast_config *cfg)
{
    akicast_config local;
    if (cfg) {
        local = *cfg;
    } else {
        akicast_config_init(&local);
    }

    try {
        auto *ctx = new akicast::Context(local);
        return reinterpret_cast<akicast_ctx *>(ctx);
    } catch (const std::bad_alloc &) {
        return nullptr;
    }
}

void akicast_destroy(akicast_ctx *ctx)
{
    delete reinterpret_cast<akicast::Context *>(ctx);
}

int akicast_connect(akicast_ctx *ctx, const char *host, uint16_t port)
{
    if (!ctx)
        return -1;
    return reinterpret_cast<akicast::Context *>(ctx)->connect(host, port);
}

void akicast_disconnect(akicast_ctx *ctx)
{
    if (!ctx)
        return;
    reinterpret_cast<akicast::Context *>(ctx)->disconnect();
}

int akicast_push_pcm(akicast_ctx *ctx, const int16_t *interleaved, size_t frames)
{
    if (!ctx)
        return -1;
    return reinterpret_cast<akicast::Context *>(ctx)->push_pcm(interleaved, frames);
}

int akicast_get_stats(const akicast_ctx *ctx, akicast_stats *out)
{
    if (!ctx || !out)
        return -1;
    reinterpret_cast<const akicast::Context *>(ctx)->get_stats(*out);
    return 0;
}

void akicast_set_volume(akicast_ctx *ctx, int volume_0_100)
{
    if (!ctx)
        return;
    reinterpret_cast<akicast::Context *>(ctx)->set_volume(volume_0_100);
}

int akicast_get_volume(const akicast_ctx *ctx)
{
    return ctx ? reinterpret_cast<const akicast::Context *>(ctx)->volume() : -1;
}

void akicast_set_latency_ms(akicast_ctx *ctx, uint32_t latency_ms)
{
    if (!ctx)
        return;
    reinterpret_cast<akicast::Context *>(ctx)->set_latency_ms(latency_ms);
}

void akicast_set_latency_auto(akicast_ctx *ctx)
{
    if (!ctx)
        return;
    reinterpret_cast<akicast::Context *>(ctx)->set_latency_auto();
}

uint32_t akicast_get_latency_ms(const akicast_ctx *ctx)
{
    return ctx ? reinterpret_cast<const akicast::Context *>(ctx)->latency_ms() : 0;
}

int akicast_is_connected(const akicast_ctx *ctx)
{
    if (!ctx)
        return 0;
    return reinterpret_cast<const akicast::Context *>(ctx)->is_connected() ? 1 : 0;
}

const char *akicast_version(void)
{
    return "0.1.0-rtsp";
}

namespace {

template <size_t N>
void copy_field(char (&dst)[N], const std::string &src)
{
    std::snprintf(dst, N, "%s", src.c_str());
}

}

int akicast_discover(uint32_t timeout_ms, akicast_discover_fn on_device, void *user)
{
    constexpr uint32_t kMaxDiscoverMs = 60000;
    if (timeout_ms == 0)
        return 0;
    std::vector<akicast::discovery::Device> found;
    try {
        if (!akicast::discovery::scan(std::min(timeout_ms, kMaxDiscoverMs), found))
            return -1;
    } catch (const std::bad_alloc &) {
        return -1;
    }

    if (on_device) {
        for (const auto &d : found) {
            akicast_device out{};
            copy_field(out.id, d.id);
            copy_field(out.name, d.name);
            copy_field(out.host, d.host);
            copy_field(out.model, d.model);
            out.port = d.port;
            on_device(&out, user);
        }
    }
    return static_cast<int>(found.size());
}
