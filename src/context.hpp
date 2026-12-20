#pragma once

#include "akicast.h"
#include "airplay/client.hpp"
#include "pcm_resampler.hpp"
#include "stream_format.hpp"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace akicast {

constexpr uint16_t kDefaultChannels = 2;
constexpr uint32_t kDefaultConnectTimeoutMs = 30000;
constexpr uint32_t kMaxConnectTimeoutMs = 600000;
constexpr size_t kPrefillFrames = kAlacFrames * 3;

constexpr uint32_t kLatencyMinMs = 32;
constexpr uint32_t kLatencyMaxMs = 2000;
constexpr uint32_t kLatencyAutoStartMs = 100;

class Context {
public:
    explicit Context(const akicast_config &cfg);
    ~Context();

    Context(const Context &) = delete;
    Context &operator=(const Context &) = delete;

    int connect(const char *host, uint16_t port);
    void disconnect();

    int push_pcm(const int16_t *interleaved, size_t frames);
    int push_f32_rate(const float *interleaved, size_t frames, uint32_t input_sample_rate);

    int set_format(uint32_t sample_rate, uint16_t bits);
    StreamFormat format() const;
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
    void end_stream(std::vector<float> &frame, std::chrono::steady_clock::time_point start, uint64_t n,
                    bool playing);
    void stop_sender();
    int push_converted(const float *interleaved, size_t frames, uint32_t input_sample_rate);
    int enqueue(const float *interleaved, size_t frames);
    uint32_t clamp_latency_frames(uint32_t frames) const;
    uint32_t latency_ms_to_frames(uint32_t ms) const;
    uint32_t latency_frames_to_ms(uint32_t frames) const;
    void apply_latency_frames(uint32_t frames);
    void auto_latency_tick();
    void apply_pending_latency(const char *why);

    akicast_config cfg_{};
    mutable std::mutex mu_;
    StreamFormat format_; /* fixed while connecting or connected */
    std::string host_;
    uint16_t port_ = 0;
    LatencyPolicy latency_policy_ = LatencyPolicy::Auto;
    uint32_t target_latency_frames_ = 0;  /* live sync offset */
    uint32_t pending_latency_frames_ = 0; /* next value to apply */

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
    std::vector<float> ring_; /* one second */
    size_t ring_frames_ = 0;
    size_t ring_write_ = 0;
    size_t ring_read_ = 0;
    size_t ring_count_ = 0;

    std::mutex push_mu_;
    FloatResampler resampler_;
    std::vector<float> resampler_output_;
    std::vector<float> push_scratch_;

    uint32_t auto_probe_floor_ = 0;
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
