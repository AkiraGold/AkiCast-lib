#include "airplay/client.hpp"
#include "airplay/volume.hpp"

#include "crypto/ed25519.hpp"
#include "crypto/x25519.hpp"
#include "env.hpp"
#include "homekit/bplist.hpp"
#include "homekit/encryption.hpp"
#include "homekit/number.hpp"
#include "homekit/tlv.hpp"
#include "homekit/util.hpp"
#include "log.hpp"

#include <openssl/rand.h>

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <climits>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <random>
#include <sstream>
#include <utility>
#include <vector>

namespace akicast::airplay {
namespace {

Bytes str_bytes(const std::string &s) { return bytes_from_str(s); }

std::string to_upper_hex(uint32_t v)
{
    std::ostringstream oss;
    oss << std::hex << std::uppercase << v;
    return oss.str();
}

uint64_t random_u64_range(uint64_t lo, uint64_t hi)
{
    std::random_device rd;
    std::mt19937_64 gen(rd());
    std::uniform_int_distribution<uint64_t> dist(lo, hi - 1);
    return dist(gen);
}

std::string base64_encode(const Bytes &in)
{
    static const char *tbl =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve(((in.size() + 2) / 3) * 4);
    size_t i = 0;
    while (i + 3 <= in.size()) {
        const uint32_t n = (uint32_t(in[i]) << 16) | (uint32_t(in[i + 1]) << 8) | uint32_t(in[i + 2]);
        out.push_back(tbl[(n >> 18) & 63]);
        out.push_back(tbl[(n >> 12) & 63]);
        out.push_back(tbl[(n >> 6) & 63]);
        out.push_back(tbl[n & 63]);
        i += 3;
    }
    if (i < in.size()) {
        uint32_t n = uint32_t(in[i]) << 16;
        out.push_back(tbl[(n >> 18) & 63]);
        if (i + 1 < in.size()) {
            n |= uint32_t(in[i + 1]) << 8;
            out.push_back(tbl[(n >> 12) & 63]);
            out.push_back(tbl[(n >> 6) & 63]);
            out.push_back('=');
        } else {
            out.push_back(tbl[(n >> 12) & 63]);
            out.push_back('=');
            out.push_back('=');
        }
    }
    return out;
}

std::string uuid_v4()
{
    uint8_t b[16];
    RAND_bytes(b, 16);
    b[6] = (b[6] & 0x0f) | 0x40;
    b[8] = (b[8] & 0x3f) | 0x80;
    char buf[37];
    std::snprintf(buf, sizeof(buf),
                  "%02X%02X%02X%02X-%02X%02X-%02X%02X-%02X%02X-%02X%02X%02X%02X%02X%02X",
                  b[0], b[1], b[2], b[3], b[4], b[5], b[6], b[7], b[8], b[9], b[10], b[11], b[12],
                  b[13], b[14], b[15]);
    return std::string(buf);
}

int header_ci_get_int(const std::map<std::string, std::string> &h, const char *key)
{
    for (const auto &kv : h) {
        std::string k = kv.first;
        std::transform(k.begin(), k.end(), k.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (k == key)
            return std::atoi(kv.second.c_str());
    }
    return 0;
}

std::string header_ci_get(const std::map<std::string, std::string> &h, const char *key)
{
    for (const auto &kv : h) {
        std::string k = kv.first;
        std::transform(k.begin(), k.end(), k.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (k == key)
            return kv.second;
    }
    return {};
}

}

Client::Client()
{
    setup_device_id_ = str_bytes("2C:61:F3:B6:64:C1");
    setup_session_uuid_ = str_bytes("8EB266BA-B741-40C5-8213-4B7A38DF8773");
}

Client::~Client() { disconnect(); }

void Client::reset_session()
{
    connected_ = false;
    state_ = RtspState::Closed;
    cseq_ = 1;
    announce_session_id_ = random_u64_range(1, 10000000000ULL);
    active_remote_ = std::to_string(random_u64_range(0, 1000000000ULL));
    session_id_.clear();
    rtsp_buffer_.clear();
    encrypted_buffer_.clear();
    pending_headers_.clear();
    pending_body_len_ = 0;
    receiver_pk_.clear();
    fpaeskey_.clear();
    aesiv_.clear();
    x25519_private_.clear();
    x25519_public_.clear();
    device_x25519_public_.clear();
    shared_secret_.clear();
    pair_setup_k_.clear();
    pair_setup_encrypt_key_.clear();
    pairing_id_.clear();
    pairing_private_.clear();
    pairing_public_.clear();
    pair_verify_encrypt_key_.clear();
    pair_verify_session_public_.clear();
    pair_verify_pairing_data_.clear();
    remote_control_port_ = 0;
    event_port_ = 0;
    audio_port_ = 0;
    credentials_.reset();
    srp_.reset();
    stop_timing_thread();
    audio_.close();
    control_.close();
    timing_.close();
    event_.close();
}

void Client::load_or_create_ed25519()
{
#ifdef _WIN32
    const std::string home = env_value("USERPROFILE");
#else
    const std::string home = env_value("HOME");
#endif
    const std::string path = home.empty() ? ".akicast_ed25519" : home + "/.akicast_ed25519";
    std::ifstream in(path, std::ios::binary);
    Bytes key(32);
    if (in) {
        in.read(reinterpret_cast<char *>(key.data()), 32);
        if (in.gcount() == 32) {
            ed25519_private_ = key;
            ed25519_public_ = crypto::ed25519_public_key(ed25519_private_);
            if (!ed25519_public_.empty())
                return;
        }
    }
    if (!crypto::ed25519_generate_keypair(ed25519_public_, ed25519_private_))
        return;
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (out)
        out.write(reinterpret_cast<const char *>(ed25519_private_.data()), 32);
}

int Client::connect(const std::string &host, uint16_t port)
{
    if (host.empty() || port == 0)
        return -1;
    disconnect();
    reset_session();
    abort_connect_.store(false, std::memory_order_release);
    load_or_create_ed25519();
    connect_deadline_ =
        std::chrono::steady_clock::now() + std::chrono::milliseconds(connect_timeout_ms_);
    if (!rtsp_.connect(host, port, std::max(1, connect_remaining_ms()), &abort_connect_)) {
        if (abort_connect_.load(std::memory_order_acquire)) {
            last_error_ = "connect aborted";
            return -4;
        }
        last_error_ = connect_remaining_ms() <= 0 ? "TCP connect timed out" : "TCP connect failed";
        return -2;
    }
    receiver_ip_ = rtsp_.peer_ip();
    if (receiver_ip_.empty()) {
        rtsp_.close();
        last_error_ = "could not determine receiver IPv4 address";
        return -2;
    }
    state_ = RtspState::AuthSetup;
    while (state_ != RtspState::Playing && state_ != RtspState::Closed) {
        if (abort_connect_.load(std::memory_order_acquire)) {
            last_error_ = "connect aborted";
            disconnect();
            return -4;
        }
        if (connect_remaining_ms() <= 0) {
            last_error_ = "connect timed out (" + std::to_string(connect_timeout_ms_) + " ms)";
            disconnect();
            return -4;
        }
        if (!send_next()) {
            disconnect();
            return -3;
        }
        Bytes headers, body;
        if (!wait_response(headers, body, connect_remaining_ms())) {
            if (last_error_.empty())
                last_error_ = connect_remaining_ms() <= 0
                                  ? "connect timed out (" + std::to_string(connect_timeout_ms_) + " ms)"
                                  : "RTSP timeout";
            disconnect();
            return -4;
        }
        if (!process_response(headers, body)) {
            disconnect();
            return -5;
        }
    }
    if (abort_connect_.load(std::memory_order_acquire)) {
        last_error_ = "connect aborted";
        disconnect();
        return -4;
    }
    if (!connected_) {
        if (last_error_.empty())
            last_error_ = "handshake failed";
        return -6;
    }
    start_rtsp_thread();
    return 0;
}

void Client::abort_connect()
{
    abort_connect_.store(true, std::memory_order_release);
    rtsp_.close();
}

void Client::disconnect()
{
    stop_timing_thread();
    if (connected_ && !session_id_.empty() && rtsp_.is_open()) {
        const std::string uri =
            "rtsp://" + client_local_ip() + "/" + std::to_string(announce_session_id_);
        send_rtsp("TEARDOWN", uri);
    }
    if (connected_)
        debug_log("retransmit stats: requests=%u resent=%u missed=%u", stat_resend_requests_.load(),
                  stat_resent_.load(), stat_resend_missed_.load());
    rtsp_.close();
    audio_.close();
    control_.close();
    timing_.close();
    event_.close();
    credentials_.reset();
    srp_.reset();
    connected_ = false;
    reported_volume_ = -1;
    state_ = RtspState::Closed;
}

int Client::send_pcm_frames(const int16_t *interleaved_352, size_t frames)
{
    if (!connected_ || state_ != RtspState::Playing || !interleaved_352 || frames != 352)
        return -1;
    send_rtp_packet(interleaved_352);
    return 0;
}

void Client::set_volume(int volume_0_100)
{
    requested_volume_ = std::clamp(volume_0_100, 0, 100);
}

void Client::set_latency_frames(uint32_t frames)
{
    /* Do not retarget sync mid-stream — that makes the receiver rate-match (pitch). */
    target_latency_frames_ = frames;
}

void Client::retarget_latency_frames(uint32_t frames)
{
    if (frames == target_latency_frames_)
        return;
    target_latency_frames_ = frames;
    if (anchor_set_)
        send_control_sync();
}

std::string Client::client_local_ip() const { return rtsp_.local_ip(); }

bool Client::send_raw(const Bytes &data) { return rtsp_.send_all(data); }

bool Client::send_rtsp(const std::string &method, const std::string &uri,
                       const std::map<std::string, std::string> &headers, const Bytes &body,
                       int *request_cseq)
{
    std::lock_guard<std::mutex> lock(rtsp_send_mu_);
    std::ostringstream req;
    req << method << " " << uri << " RTSP/1.0\r\n";
    if (request_cseq)
        *request_cseq = cseq_;
    req << "CSeq: " << cseq_++ << "\r\n";
    req << "User-Agent: AirPlay/409.16\r\n";
    req << "DACP-ID: 04F8191D99BEC6E9\r\n";
    if (!session_id_.empty())
        req << "Session: " << session_id_ << "\r\n";
    req << "Active-Remote: " << active_remote_ << "\r\n";
    req << "Client-Instance: 04F8191D99BEC6E9\r\n";
    for (const auto &kv : headers)
        req << kv.first << ": " << kv.second << "\r\n";
    if (!body.empty())
        req << "Content-Length: " << body.size() << "\r\n";
    req << "\r\n";
    Bytes plain = str_bytes(req.str());
    bytes_append(plain, body);
    if (credentials_ && state_ >= RtspState::Options) {
        Bytes enc = credentials_->encrypt(plain);
        if (enc.empty()) {
            last_error_ = "RTSP encrypt failed";
            return false;
        }
        return send_raw(enc);
    }
    return send_raw(plain);
}

void Client::feed_recv(const Bytes &raw)
{
    if (credentials_) {
        bool plaintext = raw.size() >= 8 && raw[0] == 'R' && raw[1] == 'T' && raw[2] == 'S' &&
                         raw[3] == 'P';
        if (plaintext) {
            bytes_append(rtsp_buffer_, raw);
        } else {
            bytes_append(encrypted_buffer_, raw);
            while (encrypted_buffer_.size() >= 2) {
                const uint16_t chunk_len = homekit::unpack_u16_le(bytes_left(encrypted_buffer_, 2));
                if (chunk_len > 16 * 1024) {
                    encrypted_buffer_.clear();
                    break;
                }
                if (encrypted_buffer_.size() < 2u + chunk_len + 16)
                    break;
                Bytes chunk = credentials_->decrypt(bytes_left(encrypted_buffer_, 2 + chunk_len + 16));
                if (chunk.empty()) {
                    encrypted_buffer_.clear();
                    break;
                }
                bytes_append(rtsp_buffer_, chunk);
                encrypted_buffer_.erase(encrypted_buffer_.begin(),
                                        encrypted_buffer_.begin() +
                                            static_cast<std::ptrdiff_t>(2 + chunk_len + 16));
            }
        }
    } else {
        bytes_append(rtsp_buffer_, raw);
    }
}

int Client::connect_remaining_ms() const
{
    const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(
        connect_deadline_ - std::chrono::steady_clock::now());
    return left.count() > 0 ? static_cast<int>(left.count()) : 0;
}

bool Client::wait_response(Bytes &headers_out, Bytes &body_out, int timeout_ms)
{
    headers_out.clear();
    body_out.clear();
    const auto deadline =
        std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
    while (true) {
        if (pending_body_len_ > 0) {
            if (static_cast<int>(rtsp_buffer_.size()) >= pending_body_len_) {
                body_out = bytes_left(rtsp_buffer_, static_cast<size_t>(pending_body_len_));
                rtsp_buffer_.erase(rtsp_buffer_.begin(),
                                   rtsp_buffer_.begin() + pending_body_len_);
                headers_out = pending_headers_;
                pending_headers_.clear();
                pending_body_len_ = 0;
                return true;
            }
        } else {
            const std::string buf = bytes_as_string(rtsp_buffer_);
            const size_t end = buf.find("\r\n\r\n");
            if (end != std::string::npos) {
                Bytes headers = bytes_left(rtsp_buffer_, end + 4);
                rtsp_buffer_.erase(rtsp_buffer_.begin(),
                                   rtsp_buffer_.begin() + static_cast<std::ptrdiff_t>(end + 4));
                auto hmap = parse_headers(headers);
                const int content_length = header_ci_get_int(hmap, "content-length");
                if (content_length > 0) {
                    pending_headers_ = headers;
                    pending_body_len_ = content_length;
                    if (static_cast<int>(rtsp_buffer_.size()) >= pending_body_len_) {
                        body_out = bytes_left(rtsp_buffer_, static_cast<size_t>(pending_body_len_));
                        rtsp_buffer_.erase(rtsp_buffer_.begin(),
                                           rtsp_buffer_.begin() + pending_body_len_);
                        headers_out = pending_headers_;
                        pending_headers_.clear();
                        pending_body_len_ = 0;
                        return true;
                    }
                } else {
                    headers_out = headers;
                    return true;
                }
            }
        }

        if (abort_connect_.load(std::memory_order_acquire)) {
            last_error_ = "connect aborted";
            return false;
        }
        if (std::chrono::steady_clock::now() >= deadline)
            return false;
        const int remain = static_cast<int>(
            std::chrono::duration_cast<std::chrono::milliseconds>(deadline -
                                                                  std::chrono::steady_clock::now())
                .count());
        Bytes chunk = rtsp_.recv_some(65536, std::max(1, std::min(remain, 1000)));
        if (chunk.empty()) {
            if (!rtsp_.is_open()) {
                last_error_ = "receiver closed the connection (state " +
                              std::to_string(static_cast<int>(state_)) + ")";
                return false;
            }
            continue;
        }
        debug_log("recv %zu bytes (state %d)", chunk.size(), static_cast<int>(state_));
        feed_recv(chunk);
    }
}

int Client::parse_status(const Bytes &headers) const
{
    const std::string s = bytes_as_string(headers);
    const size_t p = s.find("RTSP/1.0 ");
    if (p == std::string::npos)
        return 0;
    return std::atoi(s.c_str() + p + 9);
}

std::map<std::string, std::string> Client::parse_headers(const Bytes &headers) const
{
    std::map<std::string, std::string> out;
    const std::string s = bytes_as_string(headers);
    size_t start = 0;
    while (start < s.size()) {
        size_t end = s.find('\n', start);
        if (end == std::string::npos)
            end = s.size();
        std::string line = s.substr(start, end - start);
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        const size_t colon = line.find(':');
        if (colon != std::string::npos) {
            std::string key = line.substr(0, colon);
            std::string val = line.substr(colon + 1);
            while (!key.empty() && (key.back() == ' ' || key.back() == '\t'))
                key.pop_back();
            size_t v0 = 0;
            while (v0 < val.size() && (val[v0] == ' ' || val[v0] == '\t'))
                ++v0;
            val = val.substr(v0);
            std::string key_l = key;
            std::transform(key_l.begin(), key_l.end(), key_l.begin(),
                           [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            out[key_l] = val;
        }
        start = end + 1;
    }
    return out;
}

bool Client::send_next()
{
    switch (state_) {
    case RtspState::AuthSetup:
        return send_auth_setup();
    case RtspState::PairVerify1:
        return send_pair_verify1();
    case RtspState::PairVerify2:
        return send_pair_verify2();
    case RtspState::PairSetup1:
        return send_pair_setup1();
    case RtspState::PairSetup2:
        return send_pair_setup2();
    case RtspState::PairSetup3:
        return send_pair_setup3();
    case RtspState::Options:
        return send_options();
    case RtspState::GetInfo:
        return send_get_info();
    case RtspState::Announce:
        return send_announce();
    case RtspState::Setup:
        return send_setup();
    case RtspState::SetPeers:
        return send_set_peers();
    case RtspState::Setup2:
        return send_setup2();
    case RtspState::Record:
        return send_record();
    default:
        return false;
    }
}

bool Client::send_auth_setup()
{
    std::ostringstream req;
    req << "POST /auth-setup RTSP/1.0\r\n";
    req << "CSeq: " << cseq_++ << "\r\n";
    req << "User-Agent: AirPlay/409.16\r\n";
    req << "Content-Length: 33\r\n\r\n";
    Bytes payload = str_bytes(req.str());
    bytes_append_byte(payload, 0x01);
    const Bytes fixed = homekit::hex_to_bytes(
        "4eead04ea92e4769d2e1fbd09681d594a8ef18454a24aeafb314970da0b5a349");
    bytes_append(payload, fixed);
    return send_raw(payload);
}

bool Client::send_pair_verify1()
{
    if (!crypto::x25519_generate_keypair(x25519_public_, x25519_private_)) {
        last_error_ = "x25519 keygen failed";
        return false;
    }
    Bytes verifier = homekit::tlv_encode(
        homekit::TlvTag::Sequence, Bytes{0x01},
        {{homekit::TlvTag::PublicKey, x25519_public_}});
    std::ostringstream req;
    req << "POST /pair-verify RTSP/1.0\r\n";
    req << "User-Agent: AirPlay/409.16\r\n";
    req << "CSeq: " << cseq_++ << "\r\n";
    req << "Connection: keep-alive\r\n";
    req << "X-Apple-HKP: 3\r\n";
    req << "Content-Type: application/octet-stream\r\n";
    req << "Content-Length: " << verifier.size() << "\r\n\r\n";
    Bytes out = str_bytes(req.str());
    bytes_append(out, verifier);
    return send_raw(out);
}

bool Client::send_pair_verify2()
{
    if (pair_verify_encrypt_key_.empty() || pairing_private_.empty() ||
        pair_verify_session_public_.empty()) {
        last_error_ = "pair-verify state error";
        return false;
    }
    Bytes material = bytes_concat(x25519_public_, str_bytes(pairing_id_));
    bytes_append(material, pair_verify_session_public_);
    Bytes signed_data = crypto::ed25519_sign(material, pairing_private_);
    Bytes plain_tlv = homekit::tlv_encode(homekit::TlvTag::Username, str_bytes(pairing_id_),
                                          {{homekit::TlvTag::Signature, signed_data}});
    auto enc = homekit::encrypt_and_seal(plain_tlv, nullptr, str_bytes("PV-Msg03"),
                                         pair_verify_encrypt_key_);
    if (enc.first.empty()) {
        last_error_ = "pair-verify step 2 encrypt failed";
        return false;
    }
    Bytes enc_data = bytes_concat(enc.first, enc.second);
    Bytes body = homekit::tlv_encode(homekit::TlvTag::Sequence, Bytes{0x03},
                                     {{homekit::TlvTag::EncryptedData, enc_data}});
    std::ostringstream req;
    req << "POST /pair-verify RTSP/1.0\r\n";
    req << "User-Agent: AirPlay/409.16\r\n";
    req << "CSeq: " << cseq_++ << "\r\n";
    req << "Connection: keep-alive\r\n";
    req << "X-Apple-HKP: 3\r\n";
    req << "Content-Type: application/octet-stream\r\n";
    req << "Content-Length: " << body.size() << "\r\n\r\n";
    Bytes out = str_bytes(req.str());
    bytes_append(out, body);
    return send_raw(out);
}

bool Client::send_pair_setup1()
{
    std::vector<std::pair<uint8_t, Bytes>> pairs;
    pairs.push_back({homekit::TlvTag::PairingMethod, Bytes{0x00}});
    if (use_transient_pair_setup_)
        pairs.push_back({homekit::TlvTag::Flags, Bytes{0x10}});
    Bytes body = homekit::tlv_encode(homekit::TlvTag::Sequence, Bytes{0x01}, pairs);
    std::ostringstream req;
    req << "POST /pair-setup RTSP/1.0\r\n";
    req << "User-Agent: AirPlay/409.16\r\n";
    req << "CSeq: " << cseq_++ << "\r\n";
    req << "Connection: keep-alive\r\n";
    req << "X-Apple-HKP: " << (use_transient_pair_setup_ ? "4" : "3") << "\r\n";
    req << "Content-Type: application/octet-stream\r\n";
    req << "Content-Length: " << body.size() << "\r\n\r\n";
    Bytes out = str_bytes(req.str());
    bytes_append(out, body);
    return send_raw(out);
}

bool Client::send_pair_setup2()
{
    if (!srp_) {
        last_error_ = "pair-setup state error";
        return false;
    }
    Bytes A = srp_->compute_A();
    Bytes M1 = srp_->compute_M1();
    if (A.empty() || M1.empty()) {
        last_error_ = "SRP A/M1 failed";
        return false;
    }
    Bytes body = homekit::tlv_encode(
        homekit::TlvTag::Sequence, Bytes{0x03},
        {{homekit::TlvTag::PublicKey, A}, {homekit::TlvTag::Proof, M1}});
    std::ostringstream req;
    req << "POST /pair-setup RTSP/1.0\r\n";
    req << "User-Agent: AirPlay/409.16\r\n";
    req << "CSeq: " << cseq_++ << "\r\n";
    req << "Connection: keep-alive\r\n";
    req << "X-Apple-HKP: " << (use_transient_pair_setup_ ? "4" : "3") << "\r\n";
    req << "Content-Type: application/octet-stream\r\n";
    req << "Content-Length: " << body.size() << "\r\n\r\n";
    Bytes out = str_bytes(req.str());
    bytes_append(out, body);
    return send_raw(out);
}

bool Client::send_pair_setup3()
{
    if (pair_setup_k_.empty()) {
        last_error_ = "pair-setup state error";
        return false;
    }
    pairing_id_ = uuid_v4();
    pairing_private_.assign(32, 0);
    if (RAND_bytes(pairing_private_.data(), 32) != 1) {
        last_error_ = "RAND_bytes failed";
        return false;
    }
    pairing_public_ = crypto::ed25519_public_key(pairing_private_);
    Bytes device_hash =
        homekit::hkdf("sha512", str_bytes("Pair-Setup-Controller-Sign-Salt"), pair_setup_k_,
                      str_bytes("Pair-Setup-Controller-Sign-Info"), 32);
    Bytes material = bytes_concat(device_hash, str_bytes(pairing_id_));
    bytes_append(material, pairing_public_);
    Bytes signature = crypto::ed25519_sign(material, pairing_private_);
    Bytes sub = homekit::tlv_encode(
        homekit::TlvTag::Username, str_bytes(pairing_id_),
        {{homekit::TlvTag::PublicKey, pairing_public_}, {homekit::TlvTag::Signature, signature}});
    pair_setup_encrypt_key_ =
        homekit::hkdf("sha512", str_bytes("Pair-Setup-Encrypt-Salt"), pair_setup_k_,
                      str_bytes("Pair-Setup-Encrypt-Info"), 32);
    auto enc = homekit::encrypt_and_seal(sub, nullptr, str_bytes("PS-Msg05"), pair_setup_encrypt_key_);
    if (enc.first.empty()) {
        last_error_ = "pair-setup3 encrypt failed";
        return false;
    }
    Bytes body = homekit::tlv_encode(homekit::TlvTag::Sequence, Bytes{0x05},
                                     {{homekit::TlvTag::EncryptedData, bytes_concat(enc.first, enc.second)}});
    std::ostringstream req;
    req << "POST /pair-setup RTSP/1.0\r\n";
    req << "User-Agent: AirPlay/409.16\r\n";
    req << "CSeq: " << cseq_++ << "\r\n";
    req << "Connection: keep-alive\r\n";
    req << "X-Apple-HKP: 3\r\n";
    req << "Content-Type: application/octet-stream\r\n";
    req << "Content-Length: " << body.size() << "\r\n\r\n";
    Bytes out = str_bytes(req.str());
    bytes_append(out, body);
    return send_raw(out);
}

bool Client::send_options()
{
    std::ostringstream req;
    req << "OPTIONS * RTSP/1.0\r\n";
    req << "CSeq: " << cseq_++ << "\r\n";
    req << "User-Agent: AirPlay/409.16\r\n";
    req << "DACP-ID: 04F8191D99BEC6E9\r\n";
    req << "Active-Remote: " << active_remote_ << "\r\n";
    req << "Client-Instance: 04F8191D99BEC6E9\r\n";
    req << "Connection: keep-alive\r\n";
    req << "Apple-Challenge: SdX9kFJVxgKVMFof/Znj4Q\r\n\r\n";
    return send_raw(str_bytes(req.str()));
}

bool Client::send_get_info()
{
    std::ostringstream req;
    req << "GET /info RTSP/1.0\r\n";
    req << "CSeq: " << cseq_++ << "\r\n";
    req << "User-Agent: AirPlay/409.16\r\n";
    req << "Connection: keep-alive\r\n\r\n";
    Bytes plain = str_bytes(req.str());
    if (credentials_) {
        Bytes enc = credentials_->encrypt(plain);
        return send_raw(enc);
    }
    return send_raw(plain);
}

bool Client::send_announce()
{
    Bytes sdp = generate_sdp(base64_encode(fpaeskey_), base64_encode(aesiv_));
    const std::string uri =
        "rtsp://" + client_local_ip() + "/" + std::to_string(announce_session_id_);
    std::map<std::string, std::string> headers;
    headers["Content-Type"] = "application/sdp";
    headers["Apple-Challenge"] = "SdX9kFJVxgKVMFof/Znj4Q";
    headers["Client-Instance"] = to_upper_hex(static_cast<uint32_t>(random_u64_range(0, UINT32_MAX)));
    headers["DACP-ID"] = headers["Client-Instance"];
    headers["Active-Remote"] = std::to_string(random_u64_range(0, UINT32_MAX));
    return send_rtsp("ANNOUNCE", uri, headers, sdp);
}

bool Client::send_setup()
{
    const std::string uri =
        "rtsp://" + client_local_ip() + "/" + std::to_string(announce_session_id_);
    if (!credentials_) {
        std::map<std::string, std::string> headers;
        headers["Transport"] =
            "RTP/AVP/UDP;unicast;interleaved=0-1;mode=record;control_port=" +
            std::to_string(control_port_) + ";timing_port=" + std::to_string(timing_port_);
        return send_rtsp("SETUP", uri, headers);
    }
    Bytes plist =
        homekit::bplist_create_setup_ap2_1(setup_device_id_, setup_session_uuid_, timing_port_);
    std::ostringstream req;
    req << "SETUP " << uri << " RTSP/1.0\r\n";
    req << "CSeq: " << cseq_++ << "\r\n";
    req << "User-Agent: AirPlay/409.16\r\n";
    req << "DACP-ID: 04F8191D99BEC6E9\r\n";
    if (!session_id_.empty())
        req << "Session: " << session_id_ << "\r\n";
    req << "Active-Remote: " << active_remote_ << "\r\n";
    req << "Client-Instance: 04F8191D99BEC6E9\r\n";
    req << "Content-Type: application/x-apple-binary-plist\r\n";
    req << "Content-Length: " << plist.size() << "\r\n\r\n";
    Bytes plain = str_bytes(req.str());
    bytes_append(plain, plist);
    Bytes enc = credentials_->encrypt(plain);
    if (enc.empty()) {
        last_error_ = "SETUP encryption failed";
        return false;
    }
    return send_raw(enc);
}

bool Client::send_set_peers()
{
    const std::string uri =
        "rtsp://" + client_local_ip() + "/" + std::to_string(announce_session_id_);
    Bytes body = homekit::bplist_create_set_peers(str_bytes(receiver_ip_), str_bytes(client_local_ip()));
    std::ostringstream req;
    req << "SETPEERS " << uri << " RTSP/1.0\r\n";
    req << "CSeq: " << cseq_++ << "\r\n";
    req << "User-Agent: AirPlay/409.16\r\n";
    req << "DACP-ID: 04F8191D99BEC6E9\r\n";
    if (!session_id_.empty())
        req << "Session: " << session_id_ << "\r\n";
    req << "Active-Remote: " << active_remote_ << "\r\n";
    req << "Client-Instance: 04F8191D99BEC6E9\r\n";
    req << "Content-Type: /peer-list-changed\r\n";
    req << "Content-Length: " << body.size() << "\r\n\r\n";
    Bytes plain = str_bytes(req.str());
    bytes_append(plain, body);
    Bytes enc = credentials_->encrypt(plain);
    if (enc.empty()) {
        last_error_ = "SETPEERS encryption failed";
        return false;
    }
    return send_raw(enc);
}

bool Client::send_setup2()
{
    const std::string uri =
        "rtsp://" + client_local_ip() + "/" + std::to_string(announce_session_id_);
    Bytes body = homekit::bplist_create_setup_ap2_2(
        control_port_, credentials_->write_key(), announce_session_id_, target_latency_frames_,
        target_latency_frames_);
    std::ostringstream req;
    req << "SETUP " << uri << " RTSP/1.0\r\n";
    req << "CSeq: " << cseq_++ << "\r\n";
    req << "User-Agent: AirPlay/409.16\r\n";
    req << "DACP-ID: 04F8191D99BEC6E9\r\n";
    if (!session_id_.empty())
        req << "Session: " << session_id_ << "\r\n";
    req << "Active-Remote: " << active_remote_ << "\r\n";
    req << "Client-Instance: 04F8191D99BEC6E9\r\n";
    req << "Content-Type: application/x-apple-binary-plist\r\n";
    req << "Content-Length: " << body.size() << "\r\n\r\n";
    Bytes plain = str_bytes(req.str());
    bytes_append(plain, body);
    Bytes enc = credentials_->encrypt(plain);
    if (enc.empty()) {
        last_error_ = "SETUP2 encryption failed";
        return false;
    }
    debug_log("SETUP2 plain=%zu enc=%zu plist=%zu ctrl=%u timing=%u", plain.size(), enc.size(),
              body.size(), control_port_, timing_port_);
    return send_raw(enc);
}

bool Client::send_record()
{
    if (event_port_ > 0 && credentials_) {
        event_.connect(receiver_ip_, event_port_, std::max(1, connect_remaining_ms()));
    }
    const std::string uri =
        "rtsp://" + client_local_ip() + "/" + std::to_string(announce_session_id_);
    const uint32_t next_seq = 140;
    const uint64_t rtp_sync =
        static_cast<uint64_t>(next_seq) * 352ULL + static_cast<uint64_t>(target_latency_frames_);
    std::ostringstream req;
    req << "RECORD " << uri << " RTSP/1.0\r\n";
    req << "CSeq: " << cseq_++ << "\r\n";
    req << "User-Agent: AirPlay/409.16\r\n";
    req << "Client-Instance: 04F8191D99BEC6E9\r\n";
    req << "DACP-ID: 04F8191D99BEC6E9\r\n";
    req << "Active-Remote: " << active_remote_ << "\r\n";
    req << "X-Apple-ProtocolVersion: 1\r\n";
    req << "Range: npt=0-\r\n";
    req << "RTP-Info: seq=" << next_seq << ";rtptime=" << rtp_sync << "\r\n\r\n";
    Bytes plain = str_bytes(req.str());
    if (credentials_)
        return send_raw(credentials_->encrypt(plain));
    return send_raw(plain);
}

Bytes Client::generate_sdp(const std::string &fpaeskey_b64, const std::string &aesiv_b64) const
{
    const std::string ip = client_local_ip();
    std::ostringstream sdp;
    sdp << "v=0\r\n";
    sdp << "o=iTunes " << announce_session_id_ << " 0 IN IP4 " << ip << "\r\n";
    sdp << "s=iTunes\r\n";
    sdp << "c=IN IP4 " << ip << "\r\n";
    sdp << "t=0 0\r\n";
    sdp << "m=audio 0 RTP/AVP 96\r\n";
    sdp << "a=rtpmap:96 AppleLossless\r\n";
    sdp << "a=fmtp:96 352 0 16 40 10 14 2 255 0 0 44100\r\n";
    if (!fpaeskey_b64.empty() && !aesiv_b64.empty() && fpaeskey_.size() && aesiv_.size()) {
        sdp << "a=fpaeskey:" << fpaeskey_b64 << "\r\n";
        sdp << "a=aesiv:" << aesiv_b64 << "\r\n";
    }
    sdp << "a=min-latency:" << target_latency_frames_ << "\r\n";
    sdp << "a=max-latency:" << target_latency_frames_ << "\r\n";
    return str_bytes(sdp.str());
}

bool Client::process_pair_verify1(const Bytes &body)
{
    auto tlv = homekit::tlv_decode(body);
    if (!tlv.count(homekit::TlvTag::PublicKey) || !tlv.count(homekit::TlvTag::EncryptedData))
        return false;
    pair_verify_session_public_ = tlv[homekit::TlvTag::PublicKey];
    Bytes encrypted = tlv[homekit::TlvTag::EncryptedData];
    if (pair_verify_session_public_.size() != 32 || encrypted.size() < 16)
        return false;
    shared_secret_ = crypto::x25519_shared_secret(x25519_private_, pair_verify_session_public_);
    if (shared_secret_.empty())
        return false;
    pair_verify_encrypt_key_ =
        homekit::hkdf("sha512", str_bytes("Pair-Verify-Encrypt-Salt"), shared_secret_,
                      str_bytes("Pair-Verify-Encrypt-Info"), 32);
    Bytes ct = bytes_left(encrypted, encrypted.size() - 16);
    Bytes tag = bytes_right(encrypted, 16);
    pair_verify_pairing_data_ =
        homekit::verify_and_decrypt(ct, tag, nullptr, str_bytes("PV-Msg02"), pair_verify_encrypt_key_);
    return !pair_verify_pairing_data_.empty();
}

bool Client::process_pair_verify2()
{
    if (!credentials_ || shared_secret_.empty())
        return false;
    Bytes write_key =
        homekit::hkdf("sha512", str_bytes("Control-Salt"), shared_secret_,
                      str_bytes("Control-Write-Encryption-Key"), 32);
    Bytes read_key =
        homekit::hkdf("sha512", str_bytes("Control-Salt"), shared_secret_,
                      str_bytes("Control-Read-Encryption-Key"), 32);
    if (write_key.empty() || read_key.empty())
        return false;
    credentials_->set_write_key(write_key);
    credentials_->set_read_key(read_key);
    return true;
}

bool Client::process_response(const Bytes &headers, const Bytes &body)
{
    const int status = parse_status(headers);
    auto hmap = parse_headers(headers);
    debug_log("state=%d status=%d body=%zu", static_cast<int>(state_), status, body.size());

    if (status != 200) {
        if (status == 404 && state_ == RtspState::AuthSetup) {
            state_ = RtspState::Options;
            return true;
        }
        if ((status == 404 || status == 401 || status == 500) && state_ == RtspState::PairVerify1) {
            state_ = RtspState::Announce;
            return true;
        }
        if ((status == 404 || status == 400 || status == 500) &&
            (state_ == RtspState::PairSetup1 || state_ == RtspState::PairSetup2 ||
             state_ == RtspState::PairSetup3)) {
            srp_.reset();
            state_ = RtspState::GetInfo;
            return true;
        }
        last_error_ = "RTSP error " + std::to_string(status);
        state_ = RtspState::Closed;
        return false;
    }

    const std::string session = header_ci_get(hmap, "session");
    if (!session.empty()) {
        const size_t semi = session.find(';');
        session_id_ = semi == std::string::npos ? session : session.substr(0, semi);
    }

    switch (state_) {
    case RtspState::AuthSetup:
        state_ = RtspState::Options;
        return true;

    case RtspState::PairVerify1:
        if (!process_pair_verify1(body)) {
            last_error_ = "pair-verify step 1 failed";
            state_ = RtspState::Closed;
            return false;
        }
        state_ = RtspState::PairVerify2;
        return true;

    case RtspState::PairVerify2:
        if (!process_pair_verify2()) {
            last_error_ = "pair-verify step 2 failed";
            state_ = RtspState::Closed;
            return false;
        }
        rtsp_buffer_.clear();
        encrypted_buffer_.clear();
        pending_headers_.clear();
        pending_body_len_ = 0;
        if (!setup_rtp_sockets()) {
            last_error_ = "UDP bind failed";
            state_ = RtspState::Closed;
            return false;
        }
        announce_session_id_ = random_u64_range(1, 10000000000ULL);
        state_ = RtspState::Setup;
        return true;

    case RtspState::PairSetup1: {
        auto tlv = homekit::tlv_decode(body);
        if (!tlv.count(homekit::TlvTag::Salt) || !tlv.count(homekit::TlvTag::PublicKey)) {
            last_error_ = "pair-setup step 1 failed";
            state_ = RtspState::Closed;
            return false;
        }
        Bytes salt = tlv[homekit::TlvTag::Salt];
        Bytes B = tlv[homekit::TlvTag::PublicKey];
        Bytes secret1(32, 0);
        if (RAND_bytes(secret1.data(), 32) != 1) {
            last_error_ = "RAND_bytes failed";
            state_ = RtspState::Closed;
            return false;
        }
        srp_ = std::make_unique<homekit::SrpClient>(salt, str_bytes("Pair-Setup"),
                                                    str_bytes("3939"), secret1);
        if (!srp_->set_B(B)) {
            srp_.reset();
            last_error_ = "SRP setB failed";
            state_ = RtspState::Closed;
            return false;
        }
        state_ = RtspState::PairSetup2;
        return true;
    }

    case RtspState::PairSetup2: {
        auto tlv = homekit::tlv_decode(body);
        if (!tlv.count(homekit::TlvTag::Proof)) {
            srp_.reset();
            state_ = RtspState::GetInfo;
            return true;
        }
        if (!srp_ || !srp_->check_M2(tlv[homekit::TlvTag::Proof])) {
            srp_.reset();
            last_error_ = "pair-setup M2 failed";
            state_ = RtspState::Closed;
            return false;
        }
        Bytes K = srp_->compute_K();
        srp_.reset();
        if (K.empty()) {
            last_error_ = "pair-setup K empty";
            state_ = RtspState::Closed;
            return false;
        }
        if (use_transient_pair_setup_) {
            Bytes write_key =
                homekit::hkdf("sha512", str_bytes("Control-Salt"), K,
                              str_bytes("Control-Write-Encryption-Key"), 32);
            Bytes read_key =
                homekit::hkdf("sha512", str_bytes("Control-Salt"), K,
                              str_bytes("Control-Read-Encryption-Key"), 32);
            if (write_key.empty() || read_key.empty()) {
                last_error_ = "derive control keys failed";
                state_ = RtspState::Closed;
                return false;
            }
            credentials_ = std::make_unique<homekit::Credentials>("", Bytes{}, "", Bytes{}, Bytes{});
            credentials_->set_write_key(write_key);
            credentials_->set_read_key(read_key);
            rtsp_buffer_.clear();
            encrypted_buffer_.clear();
            pending_headers_.clear();
            pending_body_len_ = 0;
            if (!setup_rtp_sockets()) {
                last_error_ = "UDP bind failed";
                state_ = RtspState::Closed;
                return false;
            }
            announce_session_id_ = random_u64_range(1, 10000000000ULL);
            state_ = RtspState::Setup;
        } else {
            pair_setup_k_ = K;
            state_ = RtspState::PairSetup3;
        }
        return true;
    }

    case RtspState::PairSetup3: {
        auto tlv = homekit::tlv_decode(body);
        if (!tlv.count(homekit::TlvTag::EncryptedData) || pair_setup_encrypt_key_.empty()) {
            last_error_ = "pair-setup step 3 failed";
            state_ = RtspState::Closed;
            return false;
        }
        Bytes encrypted = tlv[homekit::TlvTag::EncryptedData];
        if (encrypted.size() < 16) {
            last_error_ = "pair-setup step 3 failed";
            state_ = RtspState::Closed;
            return false;
        }
        Bytes ct = bytes_left(encrypted, encrypted.size() - 16);
        Bytes tag = bytes_right(encrypted, 16);
        Bytes decrypted =
            homekit::verify_and_decrypt(ct, tag, nullptr, str_bytes("PS-Msg06"), pair_setup_encrypt_key_);
        if (decrypted.empty()) {
            last_error_ = "pair-setup step 3 decrypt failed";
            state_ = RtspState::Closed;
            return false;
        }
        auto inner = homekit::tlv_decode(decrypted);
        credentials_ = std::make_unique<homekit::Credentials>(
            "sdsds", inner[homekit::TlvTag::Username], pairing_id_, inner[homekit::TlvTag::PublicKey],
            pairing_private_);
        state_ = RtspState::PairVerify1;
        return true;
    }

    case RtspState::Options:
        state_ = RtspState::PairSetup1;
        return true;

    case RtspState::GetInfo:
        if (!homekit::bplist_extract_pk(body, receiver_pk_)) {
            last_error_ = "failed to extract receiver pk";
            state_ = RtspState::Closed;
            return false;
        }
        state_ = credentials_ ? RtspState::Setup : RtspState::Announce;
        return true;

    case RtspState::Announce:
        if (!setup_rtp_sockets()) {
            last_error_ = "UDP bind failed";
            state_ = RtspState::Closed;
            return false;
        }
        state_ = RtspState::Setup;
        return true;

    case RtspState::Setup:
        if (credentials_) {
            homekit::bplist_extract_event_port(body, event_port_);
            state_ = RtspState::SetPeers;
        } else {
            const std::string transport = header_ci_get(hmap, "transport");
            const size_t sp = transport.find("server_port=");
            if (sp != std::string::npos)
                audio_port_ = static_cast<uint16_t>(std::atoi(transport.c_str() + sp + 12));
            state_ = RtspState::Record;
        }
        return true;

    case RtspState::SetPeers:
        state_ = RtspState::Setup2;
        return true;

    case RtspState::Setup2: {
        const std::string transport = header_ci_get(hmap, "transport");
        const size_t sp = transport.find("server_port=");
        if (sp != std::string::npos)
            audio_port_ = static_cast<uint16_t>(std::atoi(transport.c_str() + sp + 12));
        const size_t cp = transport.find("control_port=");
        if (cp != std::string::npos)
            remote_control_port_ = static_cast<uint16_t>(std::atoi(transport.c_str() + cp + 13));
        uint16_t plist_data = 0, plist_ctrl = 0;
        if (homekit::bplist_extract_ap2_stream_ports(body, plist_data, plist_ctrl)) {
            if (plist_data)
                audio_port_ = plist_data;
            if (plist_ctrl)
                remote_control_port_ = plist_ctrl;
        }
        state_ = RtspState::Record;
        return true;
    }

    case RtspState::Record:
        connected_ = true;
        state_ = RtspState::Playing;
        anchor_set_ = false;
        rtp_seq_ = 140;
        rtp_ts_ = static_cast<uint64_t>(rtp_seq_) * 352ULL + static_cast<uint64_t>(target_latency_frames_);
        return true;

    default:
        return true;
    }
}

bool Client::setup_rtp_sockets()
{
    stop_timing_thread();
    audio_.close();
    control_.close();
    timing_.close();
    if (!audio_.bind(0) || !control_.bind(0) || !timing_.bind(0))
        return false;
    local_audio_port_ = audio_.local_port();
    control_port_ = control_.local_port();
    timing_port_ = timing_.local_port();
    start_timing_thread();
    return true;
}

Bytes Client::current_ntp_timestamp() const
{
    using namespace std::chrono;
    return ntp_from_unix_ns(
        duration_cast<nanoseconds>(system_clock::now().time_since_epoch()).count());
}

Bytes Client::ntp_from_unix_ns(int64_t ns) const
{
    static const uint64_t ntp_unix_offset = 2208988800ULL;
    const uint64_t sec = static_cast<uint64_t>(ns / 1000000000LL) + ntp_unix_offset;
    const uint64_t frac = (static_cast<uint64_t>(ns % 1000000000LL) << 32) / 1000000000ULL;
    Bytes ts(8, 0);
    ts[0] = static_cast<uint8_t>((sec >> 24) & 0xff);
    ts[1] = static_cast<uint8_t>((sec >> 16) & 0xff);
    ts[2] = static_cast<uint8_t>((sec >> 8) & 0xff);
    ts[3] = static_cast<uint8_t>(sec & 0xff);
    ts[4] = static_cast<uint8_t>((frac >> 24) & 0xff);
    ts[5] = static_cast<uint8_t>((frac >> 16) & 0xff);
    ts[6] = static_cast<uint8_t>((frac >> 8) & 0xff);
    ts[7] = static_cast<uint8_t>(frac & 0xff);
    return ts;
}

void Client::start_timing_thread()
{
    stop_timing_thread();
    {
        std::lock_guard lock(history_mu_);
        history_.assign(kHistory, Bytes());
        history_seq_.assign(kHistory, -1);
    }
    stat_resend_requests_ = stat_resent_ = stat_resend_missed_ = 0;
    timing_run_.store(true, std::memory_order_release);
    timing_thread_ = std::thread([this] { timing_loop(); });
    control_thread_ = std::thread([this] { control_loop(); });
}

void Client::stop_timing_thread()
{
    timing_run_.store(false, std::memory_order_release);
    if (timing_thread_.joinable())
        timing_thread_.join();
    if (control_thread_.joinable())
        control_thread_.join();
    if (rtsp_thread_.joinable())
        rtsp_thread_.join();
}

void Client::start_rtsp_thread()
{
    if (rtsp_thread_.joinable())
        return;
    rtsp_thread_ = std::thread([this] { rtsp_loop(); });
}

void Client::rtsp_loop()
{
    using clock = std::chrono::steady_clock;
    auto last_keepalive = clock::now();
    auto next_volume_poll = last_keepalive;
    int volume_cseq = 0;
    const std::string uri = "rtsp://" + client_local_ip() + "/" + std::to_string(announce_session_id_);
    const std::map<std::string, std::string> parameters = {{"Content-Type", "text/parameters"}};
    while (timing_run_.load(std::memory_order_acquire)) {
        const int requested = requested_volume_.exchange(-1);
        if (requested >= 0) {
            if (send_rtsp("SET_PARAMETER", uri, parameters, str_bytes(volume_parameter(requested))))
                next_volume_poll = clock::now();
        }
        if (clock::now() >= next_volume_poll) {
            if (!send_rtsp("GET_PARAMETER", uri, parameters, str_bytes("volume\r\n"), &volume_cseq))
                volume_cseq = 0;
            next_volume_poll = clock::now() + std::chrono::milliseconds(2500);
        }

        Bytes headers, body;
        if (wait_response(headers, body, 100)) {
            if (volume_cseq && header_ci_get_int(parse_headers(headers), "cseq") == volume_cseq) {
                if (parse_status(headers) == 200) {
                    const int reported = parse_volume_parameter(bytes_as_string(body));
                    if (reported >= 0)
                        reported_volume_ = reported;
                }
                volume_cseq = 0;
            }
        } else if (!rtsp_.is_open()) {
            last_error_ = "receiver closed the connection";
            connected_ = false;
            return;
        }
        if (clock::now() - last_keepalive >= std::chrono::seconds(15)) {
            last_keepalive = clock::now();
            if (!send_rtsp("OPTIONS", "*", {{"Connection", "keep-alive"}})) {
                last_error_ = "keep-alive send failed";
                connected_ = false;
                return;
            }
        }
    }
}

void Client::control_loop()
{
    while (timing_run_.load(std::memory_order_acquire)) {
        std::string from;
        uint16_t from_port = 0;
        Bytes msg = control_.recv_from(2048, &from, &from_port, 20);
        if (msg.size() < 8)
            continue;
        const uint8_t type = msg[1] & 0x7f;
        if (type == 0x55) {
            const uint16_t first = static_cast<uint16_t>((msg[4] << 8) | msg[5]);
            const uint16_t count = static_cast<uint16_t>((msg[6] << 8) | msg[7]);
            handle_retransmit_request(first, count);
        } else {
            debug_log("control packet type=0x%02x len=%zu", msg[1], msg.size());
        }
    }
}

void Client::handle_retransmit_request(uint16_t first_seq, uint16_t count)
{
    ++stat_resend_requests_;
    debug_log("retransmit request seq=%u count=%u", first_seq, count);
    if (count > 64)
        count = 64;
    for (uint16_t i = 0; i < count; ++i) {
        const uint16_t seq = static_cast<uint16_t>(first_seq + i);
        Bytes out = {0x80, 0xd6, 0x00, 0x01};
        {
            std::lock_guard lock(history_mu_);
            const size_t slot = seq % kHistory;
            if (history_seq_.size() != kHistory || history_seq_[slot] != static_cast<int32_t>(seq)) {
                ++stat_resend_missed_;
                continue;
            }
            bytes_append(out, history_[slot]);
        }
        control_.send_to(out, receiver_ip_, remote_control_port_);
        ++stat_resent_;
    }
}

void Client::timing_loop()
{
    while (timing_run_.load(std::memory_order_acquire)) {
        std::string from;
        uint16_t from_port = 0;
        Bytes msg = timing_.recv_from(256, &from, &from_port, 20);
        if (msg.size() < 32)
            continue;
        const Bytes rx_ntp = current_ntp_timestamp();
        uint32_t ts1 = (uint32_t(msg[24]) << 24) | (uint32_t(msg[25]) << 16) | (uint32_t(msg[26]) << 8) |
                       uint32_t(msg[27]);
        uint32_t ts2 = (uint32_t(msg[28]) << 24) | (uint32_t(msg[29]) << 16) | (uint32_t(msg[30]) << 8) |
                       uint32_t(msg[31]);
        Bytes reply(32, 0);
        reply[0] = 0x80;
        reply[1] = 0xd3;
        reply[2] = 0x00;
        reply[3] = 0x07;
        reply[8] = static_cast<uint8_t>((ts1 >> 24) & 0xff);
        reply[9] = static_cast<uint8_t>((ts1 >> 16) & 0xff);
        reply[10] = static_cast<uint8_t>((ts1 >> 8) & 0xff);
        reply[11] = static_cast<uint8_t>(ts1 & 0xff);
        reply[12] = static_cast<uint8_t>((ts2 >> 24) & 0xff);
        reply[13] = static_cast<uint8_t>((ts2 >> 16) & 0xff);
        reply[14] = static_cast<uint8_t>((ts2 >> 8) & 0xff);
        reply[15] = static_cast<uint8_t>(ts2 & 0xff);
        const Bytes tx_ntp = current_ntp_timestamp();
        for (size_t i = 0; i < 8; ++i) {
            reply[16 + i] = rx_ntp[i];
            reply[24 + i] = tx_ntp[i];
        }
        timing_.send_to(reply, from, from_port);
    }
}

void Client::encode_pcm_to_alac(const int16_t *pcm, Bytes &out) const
{
    const int bsize = 352;
    out.resize(352 * 2 * 2 + 8);
    uint8_t *p = out.data();
    int pindex = 0;
    auto pack = [pcm](int i) {
        return uint32_t(static_cast<uint16_t>(pcm[i * 2])) |
               (uint32_t(static_cast<uint16_t>(pcm[i * 2 + 1])) << 16);
    };
    uint32_t prev = pack(0);
    p[pindex++] = static_cast<uint8_t>(1 << 5);
    p[pindex++] = 0;
    p[pindex++] = static_cast<uint8_t>((1 << 4) | (1 << 1) | ((bsize & 0x80000000U) >> 31));
    p[pindex++] = static_cast<uint8_t>(((bsize & 0x7f800000U) << 1) >> 24);
    p[pindex++] = static_cast<uint8_t>(((bsize & 0x007f8000U) << 1) >> 16);
    p[pindex++] = static_cast<uint8_t>(((bsize & 0x00007f80U) << 1) >> 8);
    p[pindex] = static_cast<uint8_t>((bsize & 0x0000007fU) << 1);
    p[pindex++] |= static_cast<uint8_t>((prev & 0x00008000U) >> 15);

    for (int i = 1; i < 352; ++i) {
        const uint32_t cur = pack(i);
        p[pindex++] = static_cast<uint8_t>((prev & 0x00007f80U) >> 7);
        p[pindex++] =
            static_cast<uint8_t>(((prev & 0x0000007fU) << 1) | ((prev & 0x80000000U) >> 31));
        p[pindex++] = static_cast<uint8_t>((prev & 0x7f800000U) >> 23);
        p[pindex++] =
            static_cast<uint8_t>(((prev & 0x007f0000U) >> 15) | ((cur & 0x00008000U) >> 15));
        prev = cur;
    }
    p[pindex++] = static_cast<uint8_t>((prev & 0x00007f80U) >> 7);
    p[pindex++] = static_cast<uint8_t>(((prev & 0x0000007fU) << 1) | ((prev & 0x80000000U) >> 31));
    p[pindex++] = static_cast<uint8_t>((prev & 0x7f800000U) >> 23);
    p[pindex++] = static_cast<uint8_t>(((prev & 0x007f0000U) >> 15));
    p[pindex - 1] |= 1;
    p[pindex++] = static_cast<uint8_t>((7 >> 1) << 6);
    out.resize(static_cast<size_t>(pindex));
}

void Client::send_rtp_packet(const int16_t *pcm)
{
    if (!audio_.is_open() || audio_port_ == 0)
        return;
    if (!anchor_set_) {
        anchor_ns_ = std::chrono::duration_cast<std::chrono::nanoseconds>(
                         std::chrono::system_clock::now().time_since_epoch())
                         .count();
        anchor_rtp_ = rtp_ts_;
        anchor_set_ = true;
    }
    rtp_packet_.resize(12);
    auto *header = rtp_packet_.data();
    const uint16_t flags = (rtp_seq_ == 0) ? 0x80e0 : 0x8060;
    header[0] = static_cast<uint8_t>((flags >> 8) & 0xff);
    header[1] = static_cast<uint8_t>(flags & 0xff);
    header[2] = static_cast<uint8_t>((rtp_seq_ >> 8) & 0xff);
    header[3] = static_cast<uint8_t>(rtp_seq_ & 0xff);
    header[4] = static_cast<uint8_t>((rtp_ts_ >> 24) & 0xff);
    header[5] = static_cast<uint8_t>((rtp_ts_ >> 16) & 0xff);
    header[6] = static_cast<uint8_t>((rtp_ts_ >> 8) & 0xff);
    header[7] = static_cast<uint8_t>(rtp_ts_ & 0xff);
    const uint32_t ssrc = static_cast<uint32_t>(announce_session_id_ & 0xffffffffULL);
    header[8] = static_cast<uint8_t>((ssrc >> 24) & 0xff);
    header[9] = static_cast<uint8_t>((ssrc >> 16) & 0xff);
    header[10] = static_cast<uint8_t>((ssrc >> 8) & 0xff);
    header[11] = static_cast<uint8_t>(ssrc & 0xff);

    encode_pcm_to_alac(pcm, alac_frame_);
    const Bytes *payload = &alac_frame_;
    if (credentials_) {
        if (!credentials_->encrypt_audio(alac_frame_, {header + 4, 8}, rtp_seq_, encrypted_frame_))
            return;
        payload = &encrypted_frame_;
    }
    bytes_append(rtp_packet_, *payload);
    audio_.send_to(rtp_packet_, receiver_ip_, audio_port_);
    {
        std::lock_guard lock(history_mu_);
        if (history_.size() == kHistory) {
            const size_t slot = rtp_seq_ % kHistory;
            std::swap(history_[slot], rtp_packet_);
            history_seq_[slot] = static_cast<int32_t>(rtp_seq_);
        }
    }

    const uint16_t sync_interval =
        (target_latency_frames_ <= 3500U) ? 8 : (target_latency_frames_ <= 11025U ? 16 : 126);
    if ((rtp_seq_ % sync_interval) == 0)
        send_control_sync();
    rtp_seq_ = (rtp_seq_ + 1) & 0xffff;
    rtp_ts_ += 352;
}

void Client::send_control_sync()
{
    if (!control_.is_open() || remote_control_port_ == 0)
        return;
    Bytes packet(20, 0);
    packet[0] = 0x80;
    packet[1] = 0xd4;
    packet[2] = 0x00;
    packet[3] = 0x07;
    const uint32_t rtp_now_minus =
        static_cast<uint32_t>((rtp_ts_ >= target_latency_frames_) ? (rtp_ts_ - target_latency_frames_)
                                                                  : 0);
    packet[4] = static_cast<uint8_t>((rtp_now_minus >> 24) & 0xff);
    packet[5] = static_cast<uint8_t>((rtp_now_minus >> 16) & 0xff);
    packet[6] = static_cast<uint8_t>((rtp_now_minus >> 8) & 0xff);
    packet[7] = static_cast<uint8_t>(rtp_now_minus & 0xff);
    /* NTP from frame count, not wall clock — send-time jitter must not map into clock offset. */
    int64_t ns = anchor_ns_ + static_cast<int64_t>((rtp_ts_ - anchor_rtp_) * 1000000000ULL / 44100ULL);
    const Bytes ntp = ntp_from_unix_ns(ns);
    for (int i = 0; i < 8; ++i)
        packet[8 + i] = ntp[static_cast<size_t>(i)];
    const uint32_t rtp_now = static_cast<uint32_t>(rtp_ts_);
    packet[16] = static_cast<uint8_t>((rtp_now >> 24) & 0xff);
    packet[17] = static_cast<uint8_t>((rtp_now >> 16) & 0xff);
    packet[18] = static_cast<uint8_t>((rtp_now >> 8) & 0xff);
    packet[19] = static_cast<uint8_t>(rtp_now & 0xff);
    control_.send_to(packet, receiver_ip_, remote_control_port_);
}

}
