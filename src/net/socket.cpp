#include "net/socket.hpp"

#ifdef _WIN32
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  include <winsock2.h>
#  include <ws2tcpip.h>
#else
#  include <arpa/inet.h>
#  include <fcntl.h>
#  include <netdb.h>
#  include <netinet/in.h>
#  include <netinet/tcp.h>
#  include <sys/socket.h>
#  include <sys/types.h>
#  include <unistd.h>
#endif

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <mutex>

namespace akicast::net {

namespace {

#ifdef _WIN32
using io_t = int;
constexpr int kSendFlags = 0;

void net_init()
{
    static std::once_flag once;
    std::call_once(once, [] {
        WSADATA wsa;
        WSAStartup(MAKEWORD(2, 2), &wsa);
    });
}

void close_sock(sock_t s) { ::closesocket(static_cast<SOCKET>(s)); }
void set_nonblocking(sock_t s, bool on)
{
    u_long mode = on ? 1 : 0;
    ioctlsocket(static_cast<SOCKET>(s), FIONBIO, &mode);
}
bool connect_in_progress()
{
    const int e = WSAGetLastError();
    return e == WSAEWOULDBLOCK || e == WSAEINPROGRESS;
}
bool transient_error()
{
    const int e = WSAGetLastError();
    return e == WSAEINTR || e == WSAEWOULDBLOCK;
}
#else
using io_t = ssize_t;
#  ifdef MSG_NOSIGNAL
constexpr int kSendFlags = MSG_NOSIGNAL;
#  else
constexpr int kSendFlags = 0;
#  endif

void net_init() {}
void close_sock(sock_t s) { ::close(s); }
void set_nonblocking(sock_t s, bool on)
{
    const int flags = fcntl(s, F_GETFL, 0);
    fcntl(s, F_SETFL, on ? (flags | O_NONBLOCK) : (flags & ~O_NONBLOCK));
}
bool connect_in_progress() { return errno == EINPROGRESS || errno == EINTR; }
bool transient_error() { return errno == EINTR || errno == EAGAIN; }
#endif

bool valid(sock_t s) { return s != kInvalidSock; }

void suppress_sigpipe([[maybe_unused]] sock_t s)
{
#ifdef SO_NOSIGPIPE
    const int on = 1;
    setsockopt(s, SOL_SOCKET, SO_NOSIGPIPE, &on, sizeof(on));
#endif
}

void set_nodelay(sock_t s)
{
    const int on = 1;
    setsockopt(s, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char *>(&on), sizeof(on));
}

bool connect_timed(sock_t s, const sockaddr *addr, int len, int timeout_ms,
                   const std::atomic<bool> *cancel)
{
    if (timeout_ms <= 0)
        return ::connect(s, addr, len) == 0;

    set_nonblocking(s, true);
    bool ok = ::connect(s, addr, len) == 0;
    if (!ok && connect_in_progress()) {
        const auto deadline =
            std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
        while (!ok) {
            if (cancel && cancel->load(std::memory_order_acquire))
                break;
            const auto remain = std::chrono::duration_cast<std::chrono::milliseconds>(
                                    deadline - std::chrono::steady_clock::now())
                                    .count();
            if (remain <= 0)
                break;
            const int slice = static_cast<int>(std::min<int64_t>(remain, 100));
            fd_set wfds, efds;
            FD_ZERO(&wfds);
            FD_ZERO(&efds);
            FD_SET(s, &wfds);
            FD_SET(s, &efds);
            timeval tv{};
            tv.tv_sec = slice / 1000;
            tv.tv_usec = (slice % 1000) * 1000;
            if (select(static_cast<int>(s) + 1, nullptr, &wfds, &efds, &tv) > 0) {
                int err = 0;
                socklen_t elen = sizeof(err);
                ok = getsockopt(s, SOL_SOCKET, SO_ERROR, reinterpret_cast<char *>(&err), &elen) == 0 &&
                     err == 0;
            }
        }
    }
    set_nonblocking(s, false);
    return ok;
}

int select_readable(sock_t s, int timeout_ms)
{
    fd_set rfds;
    FD_ZERO(&rfds);
    FD_SET(s, &rfds);
    timeval tv{};
    tv.tv_sec = timeout_ms / 1000;
    tv.tv_usec = (timeout_ms % 1000) * 1000;
    return select(static_cast<int>(s) + 1, &rfds, nullptr, nullptr, &tv);
}

std::string socket_ip(sock_t fd, bool peer)
{
    if (!valid(fd))
        return {};
    sockaddr_in address{};
    auto *addr = reinterpret_cast<sockaddr *>(&address);
    socklen_t len = sizeof(address);
    const int rc = peer ? ::getpeername(fd, addr, &len) : ::getsockname(fd, addr, &len);
    char host[INET_ADDRSTRLEN];
    if (rc != 0 || address.sin_family != AF_INET ||
        !inet_ntop(AF_INET, &address.sin_addr, host, sizeof(host)))
        return {};
    return host;
}

}

TcpSocket::TcpSocket() { net_init(); }

TcpSocket::~TcpSocket()
{
    close();
}

void TcpSocket::close()
{
    if (valid(fd_)) {
        close_sock(fd_);
        fd_ = kInvalidSock;
    }
}

bool TcpSocket::connect(const std::string &host, uint16_t port, int timeout_ms,
                        const std::atomic<bool> *cancel)
{
    close();

    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);

    addrinfo hints{};
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    addrinfo *res = nullptr;
    const std::string port_str = std::to_string(port);
    if (getaddrinfo(host.c_str(), port_str.c_str(), &hints, &res) != 0 || !res)
        return false;

    sock_t fd = kInvalidSock;
    for (addrinfo *p = res; p; p = p->ai_next) {
        fd = static_cast<sock_t>(::socket(p->ai_family, p->ai_socktype, p->ai_protocol));
        if (!valid(fd))
            continue;
        int left = 0;
        if (timeout_ms > 0) {
            left = static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(
                                        deadline - std::chrono::steady_clock::now())
                                        .count());
            if (left <= 0) {
                close_sock(fd);
                fd = kInvalidSock;
                break;
            }
        }
        if (cancel && cancel->load(std::memory_order_acquire)) {
            close_sock(fd);
            fd = kInvalidSock;
            break;
        }
        if (connect_timed(fd, p->ai_addr, static_cast<int>(p->ai_addrlen), left, cancel))
            break;
        close_sock(fd);
        fd = kInvalidSock;
    }
    freeaddrinfo(res);

    if (!valid(fd))
        return false;
    suppress_sigpipe(fd);
    set_nodelay(fd);
    fd_ = fd;
    return true;
}

bool TcpSocket::send_all(const Bytes &data)
{
    if (!valid(fd_))
        return false;
    size_t sent = 0;
    while (sent < data.size()) {
        const io_t n = ::send(fd_, reinterpret_cast<const char *>(data.data()) + sent,
                              static_cast<int>(data.size() - sent), kSendFlags);
        if (n <= 0)
            return false;
        sent += static_cast<size_t>(n);
    }
    return true;
}

Bytes TcpSocket::recv_some(size_t max_bytes, int timeout_ms)
{
    if (!valid(fd_))
        return {};

    if (select_readable(fd_, timeout_ms) <= 0)
        return {};

    Bytes buf(max_bytes, 0);
    const io_t n = ::recv(fd_, reinterpret_cast<char *>(buf.data()), static_cast<int>(max_bytes), 0);
    if (n <= 0) {
        if (n == 0 || !transient_error())
            close();
        return {};
    }
    buf.resize(static_cast<size_t>(n));
    return buf;
}

std::string TcpSocket::local_ip() const
{
    const std::string ip = socket_ip(fd_, false);
    return ip.empty() ? "0.0.0.0" : ip;
}

std::string TcpSocket::peer_ip() const
{
    return socket_ip(fd_, true);
}

UdpSocket::UdpSocket() { net_init(); }

UdpSocket::~UdpSocket()
{
    close();
}

void UdpSocket::close()
{
    if (valid(fd_)) {
        close_sock(fd_);
        fd_ = kInvalidSock;
    }
}

bool UdpSocket::bind(uint16_t port)
{
    close();
    fd_ = static_cast<sock_t>(::socket(AF_INET, SOCK_DGRAM, 0));
    if (!valid(fd_))
        return false;

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons(port);
    if (::bind(fd_, reinterpret_cast<sockaddr *>(&addr), sizeof(addr)) != 0) {
        close();
        return false;
    }
    return true;
}

uint16_t UdpSocket::local_port() const
{
    if (!valid(fd_))
        return 0;
    sockaddr_in addr{};
    socklen_t len = sizeof(addr);
    if (getsockname(fd_, reinterpret_cast<sockaddr *>(&addr), &len) != 0)
        return 0;
    return ntohs(addr.sin_port);
}

bool UdpSocket::set_multicast_if(const std::string &ipv4)
{
    if (!valid(fd_))
        return false;
    in_addr addr{};
    if (inet_pton(AF_INET, ipv4.c_str(), &addr) != 1)
        return false;
    return setsockopt(fd_, IPPROTO_IP, IP_MULTICAST_IF, reinterpret_cast<const char *>(&addr),
                      sizeof(addr)) == 0;
}

bool UdpSocket::send_to(const Bytes &data, const std::string &host, uint16_t port)
{
    if (!valid(fd_))
        return false;

    sockaddr_in fast{};
    fast.sin_family = AF_INET;
    fast.sin_port = htons(port);
    if (inet_pton(AF_INET, host.c_str(), &fast.sin_addr) == 1) {
        const io_t n = ::sendto(fd_, reinterpret_cast<const char *>(data.data()),
                                static_cast<int>(data.size()), 0,
                                reinterpret_cast<sockaddr *>(&fast), sizeof(fast));
        return n == static_cast<io_t>(data.size());
    }

    addrinfo hints{};
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_DGRAM;
    addrinfo *res = nullptr;
    const std::string port_str = std::to_string(port);
    if (getaddrinfo(host.c_str(), port_str.c_str(), &hints, &res) != 0 || !res)
        return false;

    const io_t n = ::sendto(fd_, reinterpret_cast<const char *>(data.data()),
                            static_cast<int>(data.size()), 0, res->ai_addr,
                            static_cast<int>(res->ai_addrlen));
    freeaddrinfo(res);
    return n == static_cast<io_t>(data.size());
}

Bytes UdpSocket::recv_from(size_t max_bytes, std::string *from_host, uint16_t *from_port, int timeout_ms)
{
    if (!valid(fd_))
        return {};

    if (select_readable(fd_, timeout_ms) <= 0)
        return {};

    Bytes buf(max_bytes, 0);
    sockaddr_storage ss{};
    socklen_t slen = sizeof(ss);
    const io_t n = ::recvfrom(fd_, reinterpret_cast<char *>(buf.data()), static_cast<int>(max_bytes), 0,
                              reinterpret_cast<sockaddr *>(&ss), &slen);
    if (n <= 0)
        return {};
    buf.resize(static_cast<size_t>(n));

    if (ss.ss_family == AF_INET) {
        const auto *sin = reinterpret_cast<const sockaddr_in *>(&ss);
        char host[INET_ADDRSTRLEN];
        if (inet_ntop(AF_INET, &sin->sin_addr, host, sizeof(host)) != nullptr) {
            if (from_host)
                *from_host = host;
            if (from_port)
                *from_port = ntohs(sin->sin_port);
        }
    }
    return buf;
}

}
