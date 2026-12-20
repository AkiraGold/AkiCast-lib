#pragma once

#include "bytes.hpp"
#include "akicast.h"
#include "homekit/credentials.hpp"
#include "homekit/srp.hpp"
#include "net/socket.hpp"
#include "stream_format.hpp"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace akicast::airplay {

class Client {
public:
    Client();
    ~Client();

    Client(const Client &) = delete;
    Client &operator=(const Client &) = delete;

    int connect(const std::string &host, uint16_t port);

    void abort_connect();

    void disconnect();
    /* Ends the session on the receiver; packets may still follow until disconnect(). */
    void send_teardown();

    bool is_connected() const { return connected_; }

    int send_pcm_frames(const float *interleaved, size_t frames);

    /* Takes effect at the next connect. */
    void set_format(const StreamFormat &format) { format_ = format; }

    void set_volume(int volume_0_100);
    int volume() const { return connected_ ? reported_volume_.load() : -1; }
    void set_latency_frames(uint32_t frames);
    /* Push a new live sync offset (receiver re-buffers once). */
    void retarget_latency_frames(uint32_t frames);
    uint32_t target_latency_frames() const { return target_latency_frames_; }
    uint32_t resend_requests() const { return stat_resend_requests_.load(); }
    uint32_t resend_missed() const { return stat_resend_missed_.load(); }

    const std::string &last_error() const { return last_error_; }

    void set_connect_timeout_ms(int ms) { connect_timeout_ms_ = ms; }

private:
    enum class RtspState {
        AuthSetup,
        PairVerify1,
        PairVerify2,
        PairSetup1,
        PairSetup2,
        PairSetup3,
        Options,
        GetInfo,
        Announce,
        Setup,
        SetPeers,
        Setup2,
        Record,
        Playing,
        Closed
    };

    void reset_session();
    void load_or_create_ed25519();
    bool setup_rtp_sockets();
    void start_timing_thread();
    void stop_timing_thread();
    void timing_loop();
    void control_loop();
    void rtsp_loop();
    void start_rtsp_thread();
    void handle_retransmit_request(uint16_t first_seq, uint16_t count);

    bool send_raw(const Bytes &data);
    bool send_rtsp(const std::string &method, const std::string &uri,
                   const std::map<std::string, std::string> &headers = {},
                   const Bytes &body = {}, int *request_cseq = nullptr);
    bool wait_response(Bytes &headers_out, Bytes &body_out, int timeout_ms);
    int connect_remaining_ms() const;
    void feed_recv(const Bytes &raw);
    int parse_status(const Bytes &headers) const;
    std::map<std::string, std::string> parse_headers(const Bytes &headers) const;

    bool send_next();
    bool process_response(const Bytes &headers, const Bytes &body);

    bool send_auth_setup();
    bool send_pair_verify1();
    bool send_pair_verify2();
    bool send_pair_setup1();
    bool send_pair_setup2();
    bool send_pair_setup3();
    bool send_options();
    bool send_get_info();
    bool send_announce();
    bool send_setup();
    bool send_set_peers();
    bool send_setup2();
    bool send_record();

    bool process_pair_verify1(const Bytes &body);
    bool process_pair_verify2();
    Bytes generate_sdp(const std::string &fpaeskey_b64, const std::string &aesiv_b64) const;
    std::string client_local_ip() const;

    Bytes current_ntp_timestamp() const;
    Bytes ntp_from_unix_ns(int64_t unix_ns) const;
    void send_rtp_packet(const float *pcm);
    void send_control_sync();

    std::string receiver_ip_;
    std::atomic<bool> connected_{false};
    RtspState state_ = RtspState::Closed;
    int cseq_ = 1;
    uint64_t announce_session_id_ = 0;
    std::string session_id_;
    bool teardown_sent_ = false;
    std::string active_remote_ = "0";
    std::string last_error_;
    int connect_timeout_ms_ = 30000;
    std::chrono::steady_clock::time_point connect_deadline_;
    std::atomic<bool> abort_connect_{false};

    net::TcpSocket rtsp_;
    net::UdpSocket audio_;
    net::UdpSocket control_;
    net::UdpSocket timing_;
    net::TcpSocket event_;
    std::thread timing_thread_;
    std::thread control_thread_;
    std::thread rtsp_thread_;
    std::mutex rtsp_send_mu_;
    std::atomic<bool> timing_run_{false};

    static constexpr size_t kHistory = 1024;
    std::mutex history_mu_;
    std::vector<Bytes> history_;
    std::vector<int32_t> history_seq_;
    Bytes alac_frame_;
    Bytes encrypted_frame_;
    Bytes rtp_packet_;
    std::atomic<uint32_t> stat_resend_requests_{0};
    std::atomic<uint32_t> stat_resent_{0};
    std::atomic<uint32_t> stat_resend_missed_{0};

    uint16_t audio_port_ = 0;
    uint16_t local_audio_port_ = 0;
    uint16_t control_port_ = 0;
    uint16_t timing_port_ = 0;
    uint16_t remote_control_port_ = 0;
    uint16_t event_port_ = 0;
    uint32_t rtp_seq_ = 0;
    uint64_t rtp_ts_ = 0;
    bool anchor_set_ = false;
    int64_t anchor_ns_ = 0;
    uint64_t anchor_rtp_ = 0;

    Bytes ed25519_private_;
    Bytes ed25519_public_;
    Bytes x25519_private_;
    Bytes x25519_public_;
    Bytes device_x25519_public_;
    Bytes shared_secret_;
    Bytes pair_verify_encrypt_key_;
    Bytes pair_verify_session_public_;
    Bytes pair_verify_pairing_data_;
    Bytes pair_setup_k_;
    Bytes pair_setup_encrypt_key_;
    std::string pairing_id_;
    Bytes pairing_private_;
    Bytes pairing_public_;
    std::unique_ptr<homekit::Credentials> credentials_;
    std::unique_ptr<homekit::SrpClient> srp_;

    Bytes receiver_pk_;
    Bytes setup_device_id_;
    Bytes setup_session_uuid_;
    Bytes fpaeskey_;
    Bytes aesiv_;

    Bytes rtsp_buffer_;
    Bytes encrypted_buffer_;
    Bytes pending_headers_;
    int pending_body_len_ = 0;

    std::atomic<int> requested_volume_{-1};
    std::atomic<int> reported_volume_{-1};
    bool use_transient_pair_setup_ = true;
    uint32_t target_latency_frames_ = 4410;
    StreamFormat format_;
};

}
