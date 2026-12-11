#include "net/socket.hpp"

#include <arpa/inet.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <unistd.h>

#include <cerrno>
#include <cstring>

namespace akicast::net {

TcpSocket::TcpSocket() = default;

TcpSocket::~TcpSocket()
{
    close();
}

void TcpSocket::close()
{
    if (fd_ >= 0) {
        ::close(fd_);
        fd_ = -1;
    }
}

bool TcpSocket::connect(const std::string &host, uint16_t port)
{
    close();

    addrinfo hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;

    addrinfo *res = nullptr;
    const std::string port_str = std::to_string(port);
    if (getaddrinfo(host.c_str(), port_str.c_str(), &hints, &res) != 0 || !res)
        return false;

    int fd = -1;
    for (addrinfo *p = res; p; p = p->ai_next) {
        fd = ::socket(p->ai_family, p->ai_socktype, p->ai_protocol);
        if (fd < 0)
            continue;
        if (::connect(fd, p->ai_addr, p->ai_addrlen) == 0)
            break;
        ::close(fd);
        fd = -1;
    }
    freeaddrinfo(res);

    if (fd < 0)
        return false;
    fd_ = fd;
    return true;
}

bool TcpSocket::send_all(const Bytes &data)
{
    if (fd_ < 0)
        return false;
    size_t sent = 0;
    while (sent < data.size()) {
        const ssize_t n = ::send(fd_, data.data() + sent, data.size() - sent, 0);
        if (n <= 0)
            return false;
        sent += static_cast<size_t>(n);
    }
    return true;
}

Bytes TcpSocket::recv_some(size_t max_bytes, int timeout_ms)
{
    if (fd_ < 0)
        return {};

    fd_set rfds;
    FD_ZERO(&rfds);
    FD_SET(fd_, &rfds);
    timeval tv{};
    tv.tv_sec = timeout_ms / 1000;
    tv.tv_usec = (timeout_ms % 1000) * 1000;

    const int ready = select(fd_ + 1, &rfds, nullptr, nullptr, &tv);
    if (ready <= 0)
        return {};

    Bytes buf(max_bytes, 0);
    const ssize_t n = ::recv(fd_, buf.data(), max_bytes, 0);
    if (n <= 0) {
        /* peer closed / hard error: close so callers can tell this apart from a timeout */
        if (n == 0 || (errno != EINTR && errno != EAGAIN))
            close();
        return {};
    }
    buf.resize(static_cast<size_t>(n));
    return buf;
}

std::string TcpSocket::local_ip() const
{
    if (fd_ < 0)
        return "0.0.0.0";
    sockaddr_storage ss{};
    socklen_t len = sizeof(ss);
    if (getsockname(fd_, reinterpret_cast<sockaddr *>(&ss), &len) != 0)
        return "0.0.0.0";
    char host[NI_MAXHOST];
    if (getnameinfo(reinterpret_cast<sockaddr *>(&ss), len, host, sizeof(host), nullptr, 0,
                    NI_NUMERICHOST) != 0)
        return "0.0.0.0";
    return host;
}

UdpSocket::UdpSocket() = default;

UdpSocket::~UdpSocket()
{
    close();
}

void UdpSocket::close()
{
    if (fd_ >= 0) {
        ::close(fd_);
        fd_ = -1;
    }
}

bool UdpSocket::bind(uint16_t port)
{
    close();
    fd_ = ::socket(AF_INET, SOCK_DGRAM, 0);
    if (fd_ < 0)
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
    if (fd_ < 0)
        return 0;
    sockaddr_in addr{};
    socklen_t len = sizeof(addr);
    if (getsockname(fd_, reinterpret_cast<sockaddr *>(&addr), &len) != 0)
        return 0;
    return ntohs(addr.sin_port);
}

bool UdpSocket::send_to(const Bytes &data, const std::string &host, uint16_t port)
{
    if (fd_ < 0)
        return false;

    sockaddr_in fast{};
    fast.sin_family = AF_INET;
    fast.sin_port = htons(port);
    if (inet_pton(AF_INET, host.c_str(), &fast.sin_addr) == 1) {
        const ssize_t n =
            ::sendto(fd_, data.data(), data.size(), 0, reinterpret_cast<sockaddr *>(&fast), sizeof(fast));
        return n == static_cast<ssize_t>(data.size());
    }

    addrinfo hints{};
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_DGRAM;
    addrinfo *res = nullptr;
    const std::string port_str = std::to_string(port);
    if (getaddrinfo(host.c_str(), port_str.c_str(), &hints, &res) != 0 || !res)
        return false;

    const ssize_t n = ::sendto(fd_, data.data(), data.size(), 0, res->ai_addr, res->ai_addrlen);
    freeaddrinfo(res);
    return n == static_cast<ssize_t>(data.size());
}

Bytes UdpSocket::recv_from(size_t max_bytes, std::string *from_host, uint16_t *from_port, int timeout_ms)
{
    if (fd_ < 0)
        return {};

    fd_set rfds;
    FD_ZERO(&rfds);
    FD_SET(fd_, &rfds);
    timeval tv{};
    tv.tv_sec = timeout_ms / 1000;
    tv.tv_usec = (timeout_ms % 1000) * 1000;
    if (select(fd_ + 1, &rfds, nullptr, nullptr, &tv) <= 0)
        return {};

    Bytes buf(max_bytes, 0);
    sockaddr_storage ss{};
    socklen_t slen = sizeof(ss);
    const ssize_t n = ::recvfrom(fd_, buf.data(), max_bytes, 0, reinterpret_cast<sockaddr *>(&ss), &slen);
    if (n <= 0)
        return {};
    buf.resize(static_cast<size_t>(n));

    char host[NI_MAXHOST];
    char serv[NI_MAXSERV];
    if (getnameinfo(reinterpret_cast<sockaddr *>(&ss), slen, host, sizeof(host), serv, sizeof(serv),
                    NI_NUMERICHOST | NI_NUMERICSERV) == 0) {
        if (from_host)
            *from_host = host;
        if (from_port)
            *from_port = static_cast<uint16_t>(std::atoi(serv));
    }
    return buf;
}

} /* namespace akicast::net */
