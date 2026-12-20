#include "context.hpp"

#include "drift_slip.hpp"
#include "log.hpp"
#include "pcm_ring.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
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

namespace {
constexpr int64_t kSilenceNs = 300LL * 1000 * 1000; /* no non-zero audio for this long = silent */
constexpr uint32_t kSilenceApplyFrames = 62;        /* ~0.5 s of continuous silence */
constexpr uint32_t kEndDrainMaxMs = 500; /* longest wait for buffered audio when disconnecting */
constexpr uint32_t kEndGuardMs = 50;     /* silence kept flowing around the teardown */
constexpr int64_t kLatencyDebounceNs = 250LL * 1000 * 1000; /* slider settles before one retarget */
constexpr double kDriftLowSeconds = 560.0 / 44100;  /* smoothed ring fill: below = read slower */
constexpr double kDriftHighSeconds = 1320.0 / 44100; /* above = read faster; must clear the prefill level */
constexpr double kDriftFineSeconds = 80.0 / 44100;  /* off by less: 0.02 % pitch change, then 0.07 % */
constexpr double kDriftMediumSeconds = 200.0 / 44100; /* beyond: 0.28 %, the last guard against an underrun */

int64_t now_steady_ns()
{
    return std::chrono::duration_cast<std::chrono::nanoseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}
}

uint32_t Context::clamp_latency_frames(uint32_t frames) const
{
    return std::clamp(frames, kLatencyMinMs * format_.sample_rate / 1000,
                      kLatencyMaxMs * format_.sample_rate / 1000);
}

uint32_t Context::latency_ms_to_frames(uint32_t ms) const
{
    const uint64_t frames = (static_cast<uint64_t>(ms) * format_.sample_rate + 500ULL) / 1000ULL;
    return clamp_latency_frames(static_cast<uint32_t>(std::min<uint64_t>(frames, UINT32_MAX)));
}

uint32_t Context::latency_frames_to_ms(uint32_t frames) const
{
    return static_cast<uint32_t>((static_cast<uint64_t>(frames) * 1000ULL + format_.sample_rate / 2) /
                                 format_.sample_rate);
}

Context::Context(const akicast_config &cfg)
    : cfg_(cfg)
    , client_(std::make_unique<airplay::Client>())
{
    if (cfg_.sample_rate == 0)
        cfg_.sample_rate = kDefaultSampleRate;
    if (cfg_.channels == 0)
        cfg_.channels = kDefaultChannels;
    if (cfg_.bits_per_sample == 0)
        cfg_.bits_per_sample = kDefaultBits;

    format_ = {cfg_.sample_rate, cfg_.bits_per_sample};
    ring_frames_ = kDefaultSampleRate;
    if (format_.supported()) {
        ring_frames_ = format_.sample_rate;
        client_->set_format(format_);
    }
    ring_.assign(ring_frames_ * kDefaultChannels, 0.0f);
    target_latency_frames_ = pending_latency_frames_ = latency_ms_to_frames(kLatencyAutoStartMs);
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

StreamFormat Context::format() const
{
    std::lock_guard lock(mu_);
    return format_;
}

int Context::set_format(uint32_t sample_rate, uint16_t bits)
{
    const StreamFormat next{sample_rate, bits};
    if (!next.supported())
        return -4;

    std::scoped_lock lock(mu_, push_mu_, ring_mu_);
    if (connecting_.load(std::memory_order_acquire) || connected_.load(std::memory_order_acquire))
        return -2;
    const uint32_t previous_rate = format_.sample_rate;
    format_ = next;
    const auto rescale = [&](uint32_t &frames) {
        frames = clamp_latency_frames(
            static_cast<uint32_t>(static_cast<uint64_t>(frames) * sample_rate / previous_rate));
    };
    rescale(target_latency_frames_);
    rescale(pending_latency_frames_);
    rescale(auto_probe_floor_);
    ring_frames_ = sample_rate;
    ring_.assign(ring_frames_ * kDefaultChannels, 0.0f);
    ring_write_ = ring_read_ = ring_count_ = 0;
    resampler_.reset();
    client_->set_format(format_);
    client_->set_latency_frames(target_latency_frames_);
    return 0;
}

void Context::apply_latency_frames(uint32_t frames)
{
    frames = clamp_latency_frames(frames);
    pending_latency_frames_ = frames;
    /* Connected: stash only; live apply goes through apply_pending_latency. */
    if (connected_.load(std::memory_order_acquire))
        return;
    target_latency_frames_ = frames;
    if (client_)
        client_->set_latency_frames(target_latency_frames_);
}

int Context::connect(const char *host, uint16_t port)
{
    if (!host || !*host || port == 0)
        return -1;

    disconnect();
    {
        std::lock_guard lock(push_mu_);
        resampler_.reset();
    }

    {
        std::unique_lock lock(mu_);
        if (cfg_.channels != kDefaultChannels || !format_.supported()) {
            lock.unlock();
            emit(AKICAST_EVENT_ERROR, -1, "unsupported stream format");
            return -1;
        }
        connecting_.store(true, std::memory_order_release);
        host_ = host;
        port_ = port;
        target_latency_frames_ = clamp_latency_frames(pending_latency_frames_);
        if (latency_policy_ == LatencyPolicy::Auto)
            target_latency_frames_ =
                std::max(target_latency_frames_, clamp_latency_frames(auto_probe_floor_));
        client_->set_latency_frames(target_latency_frames_);
        client_->set_connect_timeout_ms(static_cast<int>(
            std::min(cfg_.connect_timeout_ms ? cfg_.connect_timeout_ms : kDefaultConnectTimeoutMs,
                     kMaxConnectTimeoutMs)));
        auto_tracking_ = false;
    }

    const int rc = client_->connect(host, port);
    if (rc != 0) {
        connecting_.store(false, std::memory_order_release);
        emit(AKICAST_EVENT_ERROR, rc, client_->last_error().c_str());
        return rc;
    }

    {
        std::lock_guard lock(ring_mu_);
        ring_write_ = ring_read_ = ring_count_ = 0;
    }
    last_audio_ns_.store(now_steady_ns(), std::memory_order_relaxed);
    connected_.store(true, std::memory_order_release);
    connecting_.store(false, std::memory_order_release);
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

    /* Raise only after sustained real underruns / missed resends (silence never counts). */
    const uint64_t events = (underruns - auto_last_underruns_) + (resend_missed - auto_last_resend_missed_);
    auto_last_underruns_ = underruns;
    auto_last_resend_requests_ = resend_requests;
    auto_last_resend_missed_ = resend_missed;

    if (now - auto_window_start_ > 10s) {
        auto_window_start_ = now;
        auto_events_ = 0;
    }
    auto_events_ += events;
    if (auto_events_ < 4)
        return;
    auto_events_ = 0;
    auto_window_start_ = now;
    auto_quiet_since_ = now;
    if (now < auto_raise_cooldown_until_)
        return;
    if (pending_latency_frames_ >= clamp_latency_frames(UINT32_MAX) &&
        target_latency_frames_ >= clamp_latency_frames(UINT32_MAX))
        return;

    /* Lands on next silence or reconnect. */
    const uint32_t baseline = std::max(pending_latency_frames_, target_latency_frames_);
    const uint32_t raised =
        clamp_latency_frames(std::max(baseline + latency_ms_to_frames(50),
                                      static_cast<uint32_t>((static_cast<uint64_t>(baseline) * 3ULL) / 2ULL)));
    auto_probe_floor_ =
        std::max(auto_probe_floor_, std::min(raised, baseline + baseline / 4));
    if (raised > pending_latency_frames_)
        pending_latency_frames_ = raised;
    auto_raise_cooldown_until_ = now + 10s;
    debug_log("auto latency hold session=%u ms; next silence/connect -> %u ms",
              latency_frames_to_ms(target_latency_frames_),
              latency_frames_to_ms(pending_latency_frames_));
}

void Context::apply_pending_latency(const char *why)
{
    std::lock_guard lock(mu_);
    const uint32_t want = clamp_latency_frames(pending_latency_frames_);
    if (!client_ || want == target_latency_frames_)
        return;
    target_latency_frames_ = want;
    client_->retarget_latency_frames(want);
    debug_log("latency retargeted (%s) -> %u ms", why, latency_frames_to_ms(want));
}

/* A receiver that runs out of packets fills the gap itself, which can be a loud burst of noise (24-bit on
 * HomePod). So fade out, let what it has buffered play, and tear down while silence is still flowing. */
void Context::end_stream(std::vector<float> &frame, std::chrono::steady_clock::time_point start, uint64_t n,
                         bool playing)
{
    const uint32_t rate = format_.sample_rate;
    const auto packets = [rate](uint32_t ms) { return (ms * rate / 1000 + kAlacFrames - 1) / kAlacFrames; };
    const uint32_t buffered_ms = std::min(client_->target_latency_frames() * 1000 / rate, kEndDrainMaxMs);
    const uint64_t teardown_at = 1 + packets(buffered_ms + kEndGuardMs);
    const uint64_t total = teardown_at + packets(kEndGuardMs);

    for (uint64_t i = 0; i < total && client_->is_connected(); ++i, ++n) {
        std::this_thread::sleep_until(
            start + std::chrono::nanoseconds(static_cast<int64_t>(n * kAlacFrames * 1000000000ULL / rate)));
        if (i == 0) {
            std::lock_guard lock(ring_mu_);
            if (playing && ring_count_ >= kAlacFrames)
                copy_pcm_ring(frame.data(), 0, ring_.data(), ring_read_, kAlacFrames, ring_frames_,
                              cfg_.channels, false);
            else /* nothing to fade: play the last packet backwards, which continues from its last sample */
                for (size_t a = 0, b = kAlacFrames - 1; a < b; ++a, --b)
                    for (size_t c = 0; c < cfg_.channels; ++c)
                        std::swap(frame[a * cfg_.channels + c], frame[b * cfg_.channels + c]);
            for (size_t j = 0; j < frame.size(); ++j)
                frame[j] *= 0.5f + 0.5f * std::cos(3.14159265f * static_cast<float>(j / cfg_.channels) /
                                                   static_cast<float>(kAlacFrames));
        } else {
            std::fill(frame.begin(), frame.end(), 0.0f);
        }
        if (i == teardown_at)
            client_->send_teardown();
        client_->send_pcm_frames(frame.data(), kAlacFrames);
    }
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

    /* Built before the clock starts: a late first packet would be made up for by draining the ring. */
    const uint32_t rate = format_.sample_rate;
    const double drift_low = kDriftLowSeconds * rate;
    const double drift_high = kDriftHighSeconds * rate;
    const SincKernel drift_kernel(1.0, 32);
    std::vector<float> drift_in((kAlacFrames + 1 + drift_kernel.taps()) * kDefaultChannels);
    DriftSlip slip;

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

    std::vector<float> frame(kAlacFrames * cfg_.channels);
    const auto start = clock::now();
    uint64_t n = 0;
    uint32_t idle_run = 0;
    uint32_t fine_slips = 0;
    uint32_t coarse_slips = 0;
    double level_ema = static_cast<double>(kPrefillFrames);
    bool rebuffer = false;
    for (;;) { /* left only through end_stream() or a lost connection */
        const auto due = start + ns(static_cast<int64_t>(n * kAlacFrames * 1000000000ULL / rate));
        if (clock::now() < due)
            std::this_thread::sleep_until(due);
        if (!sender_run_.load(std::memory_order_acquire)) {
            debug_log("drift corrections: fine=%u coarse=%u packets=%llu", fine_slips, coarse_slips,
                      static_cast<unsigned long long>(n));
            end_stream(frame, start, n, !rebuffer);
            break;
        }

        /* No non-zero audio lately: not an underrun; auto latency may land here. */
        const bool silent =
            now_steady_ns() - last_audio_ns_.load(std::memory_order_relaxed) > kSilenceNs;
        if (silent)
            rebuffer = true;

        bool have = false;
        bool hold = false;
        {
            std::lock_guard lock(ring_mu_);
            if (rebuffer && !silent && ring_count_ >= kPrefillFrames)
                rebuffer = false;
            hold = rebuffer && !silent;
            if (!hold && ring_count_ >= kAlacFrames) {
                /* Follow the producer's clock from the smoothed fill, harder only if the ring is far off. */
                level_ema += (static_cast<double>(ring_count_) - level_ema) / 32.0;
                if (!slip.active() && (level_ema < drift_low || level_ema > drift_high)) {
                    const double off = std::max(drift_low - level_ema, level_ema - drift_high) / rate;
                    const uint32_t packets = off < kDriftFineSeconds ? 16 : off < kDriftMediumSeconds ? 4 : 1;
                    slip.begin(level_ema < drift_low ? -1 : 1, packets, kAlacFrames);
                    ++(packets == 16 ? fine_slips : coarse_slips);
                }
                size_t take = kAlacFrames;
                if (slip.active()) {
                    take = slip.take();
                    if (take + drift_kernel.half() > ring_count_) { /* no look-ahead for the filter */
                        slip.cancel();
                        take = kAlacFrames;
                    }
                }

                if (!slip.active()) {
                    ring_read_ = copy_pcm_ring(frame.data(), 0, ring_.data(), ring_read_, kAlacFrames,
                                               ring_frames_, cfg_.channels, false);
                } else {
                    /* The filter also reads half() frames ahead, and behind into frames already sent. */
                    const size_t behind = drift_kernel.half() - 1;
                    copy_pcm_ring(drift_in.data(), 0, ring_.data(),
                                  (ring_read_ + ring_frames_ - behind) % ring_frames_,
                                  take + drift_kernel.taps() - 1, ring_frames_, kDefaultChannels, false);
                    ring_read_ = (ring_read_ + take) % ring_frames_;
                    slip.render(drift_kernel, drift_in.data(), frame.data());
                }
                ring_count_ -= take;
                have = true;
            }
        }
        if (!have) {
            slip.cancel();
            std::fill(frame.begin(), frame.end(), 0.0f);
            if (!silent && !hold)
                underruns_.fetch_add(1, std::memory_order_relaxed);
        }
        if (!silent)
            idle_run = 0;
        else if (++idle_run == kSilenceApplyFrames)
            apply_pending_latency("silence");
        ++n;

        if (latency_apply_requested_.load(std::memory_order_acquire) &&
            now_steady_ns() - latency_request_ns_.load(std::memory_order_relaxed) >= kLatencyDebounceNs) {
            latency_apply_requested_.store(false, std::memory_order_release);
            apply_pending_latency("user");
        }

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
    std::lock_guard lock(push_mu_);
    try {
        push_scratch_.resize(frames * 2);
    } catch (const std::bad_alloc &) {
        return -5;
    }
    for (size_t i = 0; i < push_scratch_.size(); ++i)
        push_scratch_[i] = static_cast<float>(interleaved[i]) / 32768.0f;
    return push_converted(push_scratch_.data(), frames, format_.sample_rate);
}

int Context::push_f32_rate(const float *interleaved, size_t frames, uint32_t input_sample_rate)
{
    if (!interleaved || frames == 0)
        return -1;
    std::lock_guard lock(push_mu_);
    return push_converted(interleaved, frames, input_sample_rate);
}

/* push_mu_ held, which also keeps format_ stable. */
int Context::push_converted(const float *interleaved, size_t frames, uint32_t input_sample_rate)
{
    if (input_sample_rate < 8000 || input_sample_rate > 192000)
        return -4;
    if (!connected_.load(std::memory_order_acquire))
        return -2;

    if (input_sample_rate == format_.sample_rate) {
        resampler_.reset();
        return enqueue(interleaved, frames);
    }
    try {
        if (!resampler_.process(interleaved, frames, input_sample_rate, format_.sample_rate,
                                resampler_output_))
            return -4;
    } catch (const std::bad_alloc &) {
        resampler_.reset();
        resampler_output_.clear();
        return -5;
    }
    if (resampler_output_.empty())
        return 0;
    return enqueue(resampler_output_.data(), resampler_output_.size() / 2);
}

int Context::enqueue(const float *interleaved, size_t frames)
{
    /* Below half a 16-bit step is silence at either depth as far as underrun tracking goes. */
    const bool has_signal = std::any_of(interleaved, interleaved + frames * cfg_.channels,
                                        [](float v) { return std::abs(v) > 0.5f / 32768.0f; });

    std::lock_guard lock(ring_mu_);
    if (!connected_.load(std::memory_order_acquire))
        return -2;
    if (has_signal)
        last_audio_ns_.store(now_steady_ns(), std::memory_order_relaxed);
    const size_t accepted = std::min(ring_frames_ - ring_count_, frames);
    if (accepted) {
        ring_write_ = copy_pcm_ring(ring_.data(), ring_write_, interleaved, 0, accepted,
                                    ring_frames_, cfg_.channels, true);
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
    out.queue_capacity_frames = static_cast<uint32_t>(ring_frames_);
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
    if (connected_.load(std::memory_order_acquire)) {
        latency_request_ns_.store(now_steady_ns(), std::memory_order_relaxed);
        latency_apply_requested_.store(true, std::memory_order_release);
    }
}

void Context::set_latency_auto()
{
    std::lock_guard lock(mu_);
    latency_policy_ = LatencyPolicy::Auto;
    auto_tracking_ = false;
    pending_latency_frames_ = std::max(pending_latency_frames_, target_latency_frames_);
    if (!connected_.load(std::memory_order_acquire)) {
        target_latency_frames_ = pending_latency_frames_;
        if (client_)
            client_->set_latency_frames(target_latency_frames_);
    }
}

uint32_t Context::latency_ms() const
{
    std::lock_guard lock(mu_);
    return latency_frames_to_ms(target_latency_frames_);
}

}
