#pragma once

#include "akicast.h"
#include "airplay/client.hpp"

#include <atomic>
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

uint32_t latency_frames_for_mode(int mode);

class Context {
public:
    explicit Context(const akicast_config &cfg);
    ~Context();

    Context(const Context &) = delete;
    Context &operator=(const Context &) = delete;

    int connect(const char *host, uint16_t port);
    void disconnect();

    int push_pcm(const int16_t *interleaved, size_t frames);

    void set_volume(int volume_0_100);
    int volume() const { return is_connected() ? client_->volume() : -1; }
    void set_latency_mode(int mode);

    bool is_connected() const { return connected_.load(std::memory_order_acquire); }
    uint64_t underruns() const { return underruns_.load(std::memory_order_relaxed); }

    uint64_t frames_accepted() const { return frames_accepted_.load(std::memory_order_relaxed); }
    uint64_t frames_dropped() const { return frames_dropped_.load(std::memory_order_relaxed); }

private:
    void emit(akicast_event event, int code, const char *message);
    void sender_loop();
    void stop_sender();

    akicast_config cfg_{};
    std::mutex mu_;
    std::string host_;
    uint16_t port_ = 0;
    int latency_mode_ = AKICAST_LATENCY_NORMAL;
    uint32_t target_latency_frames_ = 88200;

    std::atomic<bool> connected_{false};
    std::atomic<uint64_t> frames_accepted_{0};
    std::atomic<uint64_t> frames_dropped_{0};
    std::atomic<uint64_t> underruns_{0};
    std::atomic<bool> sender_run_{false};
    std::thread sender_;

    std::mutex ring_mu_;
    std::vector<int16_t> ring_;
    size_t ring_write_ = 0;
    size_t ring_read_ = 0;
    size_t ring_count_ = 0;

    std::unique_ptr<airplay::Client> client_;
};

}
