#pragma once

#include "bytes.hpp"

#include <atomic>
#include <cstdint>
#include <string>

namespace akicast::net {

#ifdef _WIN32
using sock_t = uintptr_t;
constexpr sock_t kInvalidSock = ~static_cast<sock_t>(0);
#else
using sock_t = int;
constexpr sock_t kInvalidSock = -1;
#endif

class TcpSocket {
public:
    TcpSocket();
    ~TcpSocket();

    TcpSocket(const TcpSocket &) = delete;
    TcpSocket &operator=(const TcpSocket &) = delete;

    /* timeout_ms<=0: OS default; DNS not covered by timeout */
    bool connect(const std::string &host, uint16_t port, int timeout_ms = 0,
                 const std::atomic<bool> *cancel = nullptr);
    void close();
    bool is_open() const { return fd_ != kInvalidSock; }

    bool send_all(const Bytes &data);
    Bytes recv_some(size_t max_bytes, int timeout_ms = 5000);

    std::string local_ip() const;
    std::string peer_ip() const;

private:
    sock_t fd_ = kInvalidSock;
};

class UdpSocket {
public:
    UdpSocket();
    ~UdpSocket();

    UdpSocket(const UdpSocket &) = delete;
    UdpSocket &operator=(const UdpSocket &) = delete;

    bool bind(uint16_t port = 0);
    void close();
    bool is_open() const { return fd_ != kInvalidSock; }
    uint16_t local_port() const;

    bool set_multicast_if(const std::string &ipv4);
    bool send_to(const Bytes &data, const std::string &host, uint16_t port);
    Bytes recv_from(size_t max_bytes, std::string *from_host, uint16_t *from_port, int timeout_ms = 1000);

private:
    sock_t fd_ = kInvalidSock;
};

}
