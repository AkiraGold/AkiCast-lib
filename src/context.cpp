#include "context.hpp"

#include "log.hpp"
#include "pcm_ring.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#ifdef _WIN32
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  include <windows.h>
#  include <avrt.h>
#  include <timeapi.h>
#endif

namespace akicast {

uint32_t latency_frames_for_mode(int mode)
{
    switch (mode) {
    case AKICAST_LATENCY_GAMING_TURBO:
        return 2400U;
    case AKICAST_LATENCY_GAMING_EXTREME:
        return 2601U;
    case AKICAST_LATENCY_GAMING_ULTRA:
        return 3000U;
    case AKICAST_LATENCY_GAMING:
        return 4410U;
    case AKICAST_LATENCY_LOW:
        return 11025U;
    case AKICAST_LATENCY_NORMAL:
    default:
        return 88200U;
    }
}

Context::Context(const akicast_config &cfg)
    : cfg_(cfg)
    , target_latency_frames_(latency_frames_for_mode(AKICAST_LATENCY_NORMAL))
    , client_(std::make_unique<airplay::Client>())
{
    if (cfg_.sample_rate == 0)
        cfg_.sample_rate = kDefaultSampleRate;
    if (cfg_.channels == 0)
        cfg_.channels = kDefaultChannels;

    ring_.assign(kPcmRingFrames * cfg_.channels, 0);
}

Context::~Context()
{
    disconnect();
}

void Context::emit(akicast_event event, int code, const char *message)
{
    if (cfg_.on_event)
        cfg_.on_event(reinterpret_cast<akicast_ctx *>(this), event, code, message, cfg_.user);
}

int Context::connect(const char *host, uint16_t port)
{
    if (!host || !*host || port == 0)
        return -1;

    disconnect();

    {
        std::lock_guard lock(mu_);
        host_ = host;
        port_ = port;
        client_->set_latency_mode(latency_mode_);
        client_->set_connect_timeout_ms(static_cast<int>(
            std::min(cfg_.connect_timeout_ms ? cfg_.connect_timeout_ms : kDefaultConnectTimeoutMs,
                     kMaxConnectTimeoutMs)));
    }

    const int rc = client_->connect(host, port);
    if (rc != 0) {
        emit(AKICAST_EVENT_ERROR, rc, client_->last_error().c_str());
        return rc;
    }

    {
        std::lock_guard lock(ring_mu_);
        ring_write_ = ring_read_ = ring_count_ = 0;
    }
    connected_.store(true, std::memory_order_release);
    sender_run_.store(true, std::memory_order_release);
    sender_ = std::thread([this] { sender_loop(); });
    emit(AKICAST_EVENT_CONNECTED, 0, "connected");
    return 0;
}

void Context::disconnect()
{
    const bool was = connected_.exchange(false, std::memory_order_acq_rel);
    stop_sender();
    if (was)
        debug_log("underruns=%llu dropped=%llu", static_cast<unsigned long long>(underruns_.load()),
                  static_cast<unsigned long long>(frames_dropped_.load()));
    if (client_)
        client_->disconnect();

    {
        std::lock_guard lock(ring_mu_);
        ring_write_ = ring_read_ = ring_count_ = 0;
    }
    if (was)
        emit(AKICAST_EVENT_DISCONNECTED, 0, "disconnected");
}

void Context::stop_sender()
{
    sender_run_.store(false, std::memory_order_release);
    if (!sender_.joinable())
        return;
    if (sender_.get_id() == std::this_thread::get_id())
        sender_.detach(); /* avoid deadlock if disconnect runs from a sender-thread callback */
    else
        sender_.join();
}

void Context::sender_loop()
{
#ifdef _WIN32
    /* default ~15.6ms timer tick would wreck 8ms packet pacing */
    struct TimerRes {
        TimerRes() { timeBeginPeriod(1); }
        ~TimerRes() { timeEndPeriod(1); }
    } timer_res;
#endif
    using clock = std::chrono::steady_clock;
    using ns = std::chrono::nanoseconds;

    while (sender_run_.load(std::memory_order_acquire)) {
        {
            std::lock_guard lock(ring_mu_);
            if (ring_count_ >= kPrefillFrames)
                break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }

#ifdef _WIN32
    struct AudioScheduling {
        DWORD task_id = 0;
        HANDLE task = AvSetMmThreadCharacteristicsW(L"Audio", &task_id);
        ~AudioScheduling()
        {
            if (task)
                AvRevertMmThreadCharacteristics(task);
        }
    } audio_scheduling;
#endif

    std::vector<int16_t> frame(kAlacFrames * cfg_.channels);
    const auto start = clock::now();
    uint64_t n = 0;
    while (sender_run_.load(std::memory_order_acquire)) {
        const auto due = start + ns(static_cast<int64_t>(n * kAlacFrames * 1000000000ULL / kDefaultSampleRate));
        if (clock::now() < due)
            std::this_thread::sleep_until(due);
        if (!sender_run_.load(std::memory_order_acquire))
            break;

        bool have = false;
        {
            std::lock_guard lock(ring_mu_);
            if (ring_count_ >= kAlacFrames) {
                ring_read_ = copy_pcm_ring(frame.data(), 0, ring_.data(), ring_read_, kAlacFrames,
                                           kPcmRingFrames, cfg_.channels, false);
                ring_count_ -= kAlacFrames;
                have = true;
            }
        }
        if (!have) {
            std::fill(frame.begin(), frame.end(), int16_t(0));
            underruns_.fetch_add(1, std::memory_order_relaxed);
        }
        ++n;

        if (!client_->is_connected()) {
            if (connected_.exchange(false, std::memory_order_acq_rel)) {
                emit(AKICAST_EVENT_ERROR, -10, client_->last_error().c_str());
                emit(AKICAST_EVENT_DISCONNECTED, 0, "connection lost");
            }
            return;
        }
        client_->send_pcm_frames(frame.data(), kAlacFrames);
    }
}

int Context::push_pcm(const int16_t *interleaved, size_t frames)
{
    if (!interleaved || frames == 0)
        return -1;
    if (!connected_.load(std::memory_order_acquire))
        return -2;
    if (cfg_.channels != 2 || cfg_.sample_rate != 44100)
        return -3;

    std::lock_guard lock(ring_mu_);
    if (!connected_.load(std::memory_order_acquire))
        return -2;
    const size_t accepted = std::min(kPcmRingFrames - ring_count_, frames);
    if (accepted) {
        ring_write_ = copy_pcm_ring(ring_.data(), ring_write_, interleaved, 0, accepted,
                                    kPcmRingFrames, cfg_.channels, true);
        ring_count_ += accepted;
    }
    frames_dropped_.fetch_add(frames - accepted, std::memory_order_relaxed);
    frames_accepted_.fetch_add(accepted, std::memory_order_relaxed);
    return static_cast<int>(accepted);
}

void Context::get_stats(akicast_stats &out) const
{
    std::lock_guard lock(ring_mu_);
    out.frames_accepted = frames_accepted_.load(std::memory_order_relaxed);
    out.frames_dropped = frames_dropped_.load(std::memory_order_relaxed);
    out.underruns = underruns_.load(std::memory_order_relaxed);
    out.queued_frames = static_cast<uint32_t>(ring_count_);
    out.queue_capacity_frames = kPcmRingFrames;
}

void Context::set_volume(int volume_0_100)
{
    client_->set_volume(volume_0_100);
}

void Context::set_latency_mode(int mode)
{
    latency_mode_ = mode;
    target_latency_frames_ = latency_frames_for_mode(mode);
    if (client_)
        client_->set_latency_mode(mode);
}

}
