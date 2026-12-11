#include "akicast.h"
#include "context.hpp"

#include <new>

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

void akicast_set_volume(akicast_ctx *ctx, int volume_0_100)
{
    if (!ctx)
        return;
    reinterpret_cast<akicast::Context *>(ctx)->set_volume(volume_0_100);
}

void akicast_set_latency_mode(akicast_ctx *ctx, int mode)
{
    if (!ctx)
        return;
    reinterpret_cast<akicast::Context *>(ctx)->set_latency_mode(mode);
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
