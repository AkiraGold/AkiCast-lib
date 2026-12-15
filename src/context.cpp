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

uint32_t clamp_latency_frames(uint32_t frames)
{
    return std::clamp(frames, kLatencyMinFrames, kLatencyMaxFrames);
}

uint32_t latency_ms_to_frames(uint32_t ms)
{
    const uint64_t frames = (static_cast<uint64_t>(ms) * kDefaultSampleRate + 500ULL) / 1000ULL;
    return clamp_latency_frames(frames > 0 ? static_cast<uint32_t>(frames) : kLatencyMinFrames);
}

uint32_t latency_frames_to_ms(uint32_t frames)
{
    return static_cast<uint32_t>((static_cast<uint64_t>(frames) * 1000ULL + kDefaultSampleRate / 2) /
                                 kDefaultSampleRate);
}

Context::Context(const akicast_config &cfg)
    : cfg_(cfg)
    , client_(std::make_unique<airplay::Client>())
{
    if (cfg_.sample_rate == 0)
        cfg_.sample_rate = kDefaultSampleRate;
    if (cfg_.channels == 0)
        cfg_.channels = kDefaultChannels;

    ring_.assign(kPcmRingFrames * cfg_.channels, 0);
    client_->set_latency_frames(target_latency_frames_);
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

void Context::apply_latency_frames(uint32_t frames)
{
    target_latency_frames_ = clamp_latency_frames(frames);
    if (client_)
        client_->set_latency_frames(target_latency_frames_);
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
        client_->set_latency_frames(target_latency_frames_);
        client_->set_connect_timeout_ms(static_cast<int>(
            std::min(cfg_.connect_timeout_ms ? cfg_.connect_timeout_ms : kDefaultConnectTimeoutMs,
                     kMaxConnectTimeoutMs)));
        auto_tracking_ = false;
        auto_probe_floor_ = kLatencyMinFrames;
    }

    connecting_.store(true, std::memory_order_release);
    const int rc = client_->connect(host, port);
    connecting_.store(false, std::memory_order_release);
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
    if (connecting_.load(std::memory_order_acquire)) {
        client_->abort_connect();
        return;
    }
    const bool was = connected_.exchange(false, std::memory_order_acq_rel);
    stop_sender();
    if (was)
        debug_log("underruns=%llu dropped=%llu latency_ms=%u",
                  static_cast<unsigned long long>(underruns_.load()),
                  static_cast<unsigned long long>(frames_dropped_.load()), latency_ms());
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

void Context::auto_latency_tick()
{
    using clock = std::chrono::steady_clock;
    using namespace std::chrono_literals;

    std::lock_guard lock(mu_);
    if (latency_policy_ != LatencyPolicy::Auto || !client_)
        return;

    const auto now = clock::now();
    const uint64_t underruns = underruns_.load(std::memory_order_relaxed);
    const uint32_t resend_requests = client_->resend_requests();
    const uint32_t resend_missed = client_->resend_missed();

    if (!auto_tracking_) {
        auto_tracking_ = true;
        auto_window_start_ = now;
        auto_quiet_since_ = now;
        auto_raise_cooldown_until_ = now;
        auto_last_underruns_ = underruns;
        auto_last_resend_requests_ = resend_requests;
        auto_last_resend_missed_ = resend_missed;
        return;
    }

    const bool hard_trouble =
        underruns > auto_last_underruns_ || resend_missed > auto_last_resend_missed_;
    const bool trouble = hard_trouble || resend_requests > auto_last_resend_requests_ + 2;
    if (trouble) {
        auto_quiet_since_ = now;
        if (now >= auto_raise_cooldown_until_ && target_latency_frames_ < kLatencyMaxFrames &&
            (hard_trouble || now - auto_window_start_ >= 2s)) {
            const uint32_t raised =
                std::max(target_latency_frames_ + latency_ms_to_frames(50),
                         static_cast<uint32_t>((static_cast<uint64_t>(target_latency_frames_) * 3ULL) / 2ULL));
            auto_probe_floor_ = std::max(
                auto_probe_floor_,
                std::min(raised, target_latency_frames_ + target_latency_frames_ / 4));
            apply_latency_frames(raised);
            auto_raise_cooldown_until_ = now + 2s;
            auto_window_start_ = now;
            debug_log("auto latency raise -> %u ms", latency_frames_to_ms(target_latency_frames_));
        }
        auto_last_underruns_ = underruns;
        auto_last_resend_requests_ = resend_requests;
        auto_last_resend_missed_ = resend_missed;
        return;
    }

    auto_last_underruns_ = underruns;
    auto_last_resend_requests_ = resend_requests;
    auto_last_resend_missed_ = resend_missed;

    if (now < auto_raise_cooldown_until_)
        return;
    if (now - auto_quiet_since_ < 3s)
        return;
    if (target_latency_frames_ <= auto_probe_floor_)
        return;

    const uint32_t lowered =
        std::max(auto_probe_floor_,
                 static_cast<uint32_t>((static_cast<uint64_t>(target_latency_frames_) * 4ULL) / 5ULL));
    if (lowered >= target_latency_frames_)
        return;
    apply_latency_frames(lowered);
    auto_quiet_since_ = now;
    auto_window_start_ = now;
    debug_log("auto latency lower -> %u ms", latency_frames_to_ms(target_latency_frames_));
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
        if ((n & 15) == 0)
            auto_latency_tick();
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

void Context::set_latency_ms(uint32_t latency_ms)
{
    std::lock_guard lock(mu_);
    latency_policy_ = LatencyPolicy::Fixed;
    auto_tracking_ = false;
    apply_latency_frames(latency_ms_to_frames(latency_ms));
}

void Context::set_latency_auto()
{
    std::lock_guard lock(mu_);
    latency_policy_ = LatencyPolicy::Auto;
    auto_tracking_ = false;
    auto_probe_floor_ = kLatencyMinFrames;
    apply_latency_frames(target_latency_frames_);
}

uint32_t Context::latency_ms() const
{
    return latency_frames_to_ms(target_latency_frames_);
}

}
