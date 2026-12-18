#pragma once

#include "akicast.h"
#include "airplay/client.hpp"
#include "pcm_resampler.hpp"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace akicast {

constexpr uint32_t kDefaultSampleRate = 44100;
constexpr uint16_t kDefaultChannels = 2;
constexpr uint32_t kDefaultConnectTimeoutMs = 30000;
constexpr uint32_t kMaxConnectTimeoutMs = 600000;
constexpr size_t kPcmRingFrames = 44100;
constexpr size_t kAlacFrames = 352;
constexpr size_t kPrefillFrames = kAlacFrames * 3;

constexpr uint32_t kLatencyMinFrames = 1411;   /* ~32 ms */
constexpr uint32_t kLatencyMaxFrames = 88200;  /* ~2000 ms */
constexpr uint32_t kLatencyAutoStartFrames = 4410; /* ~100 ms */

uint32_t clamp_latency_frames(uint32_t frames);
uint32_t latency_ms_to_frames(uint32_t ms);
uint32_t latency_frames_to_ms(uint32_t frames);

class Context {
public:
    explicit Context(const akicast_config &cfg);
    ~Context();

    Context(const Context &) = delete;
    Context &operator=(const Context &) = delete;

    int connect(const char *host, uint16_t port);
    void disconnect();

    int push_pcm(const int16_t *interleaved, size_t frames);
    int push_pcm_rate(const int16_t *interleaved, size_t frames, uint32_t input_sample_rate);
    void get_stats(akicast_stats &out) const;

    void set_volume(int volume_0_100);
    int volume() const { return is_connected() ? client_->volume() : -1; }
    void set_latency_ms(uint32_t latency_ms);
    void set_latency_auto();
    uint32_t latency_ms() const;

    bool is_connected() const { return connected_.load(std::memory_order_acquire); }

private:
    enum class LatencyPolicy { Fixed, Auto };

    void emit(akicast_event event, int code, const char *message);
    void sender_loop();
    void stop_sender();
    void apply_latency_frames(uint32_t frames);
    void auto_latency_tick();
    void apply_pending_latency(const char *why);

    akicast_config cfg_{};
    std::mutex mu_;
    std::string host_;
    uint16_t port_ = 0;
    LatencyPolicy latency_policy_ = LatencyPolicy::Auto;
    uint32_t target_latency_frames_ = kLatencyAutoStartFrames; /* live sync offset */
    uint32_t pending_latency_frames_ = kLatencyAutoStartFrames; /* next value to apply */

    std::atomic<bool> connected_{false};
    std::atomic<bool> connecting_{false};
    std::atomic<uint64_t> frames_accepted_{0};
    std::atomic<uint64_t> frames_dropped_{0};
    std::atomic<uint64_t> underruns_{0};
    std::atomic<bool> latency_apply_requested_{false};
    std::atomic<int64_t> latency_request_ns_{0};
    uint32_t auto_events_ = 0;
    std::atomic<int64_t> last_audio_ns_{0}; /* steady clock of the last non-zero push */
    std::atomic<bool> sender_run_{false};
    std::thread sender_;

    mutable std::mutex ring_mu_;
    std::vector<int16_t> ring_;
    size_t ring_write_ = 0;
    size_t ring_read_ = 0;
    size_t ring_count_ = 0;

    std::mutex resampler_mu_;
    PcmResampler resampler_;
    std::vector<int16_t> resampler_output_;

    uint32_t auto_probe_floor_ = kLatencyMinFrames;
    uint64_t auto_last_underruns_ = 0;
    uint32_t auto_last_resend_requests_ = 0;
    uint32_t auto_last_resend_missed_ = 0;
    std::chrono::steady_clock::time_point auto_window_start_{};
    std::chrono::steady_clock::time_point auto_quiet_since_{};
    std::chrono::steady_clock::time_point auto_raise_cooldown_until_{};
    bool auto_tracking_ = false;

    std::unique_ptr<airplay::Client> client_;
};

}
