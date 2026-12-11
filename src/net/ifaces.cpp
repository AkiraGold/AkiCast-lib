#include "net/ifaces.hpp"

#ifdef _WIN32
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  include <winsock2.h>
#  include <ws2tcpip.h>
#  include <iphlpapi.h>
#else
#  include <arpa/inet.h>
#  include <ifaddrs.h>
#  include <net/if.h>
#  include <netinet/in.h>
#  include <sys/socket.h>
#endif

#include <algorithm>
#include <cstring>

namespace akicast::net {

namespace {

void add_address(std::vector<std::string> &out, const in_addr &addr)
{
    const auto *b = reinterpret_cast<const unsigned char *>(&addr);
    if (b[0] == 169 && b[1] == 254)
        return;
    char text[INET_ADDRSTRLEN];
    if (!inet_ntop(AF_INET, &addr, text, sizeof(text)))
        return;
    if (std::find(out.begin(), out.end(), text) == out.end())
        out.emplace_back(text);
}

}

std::vector<std::string> local_ipv4_addresses()
{
    std::vector<std::string> out;

#ifdef _WIN32
    ULONG size = 16384;
    std::vector<unsigned char> buf(size);
    constexpr ULONG flags = GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER;
    ULONG rc = GetAdaptersAddresses(AF_INET, flags, nullptr,
                                    reinterpret_cast<IP_ADAPTER_ADDRESSES *>(buf.data()), &size);
    if (rc == ERROR_BUFFER_OVERFLOW) {
        buf.resize(size);
        rc = GetAdaptersAddresses(AF_INET, flags, nullptr,
                                  reinterpret_cast<IP_ADAPTER_ADDRESSES *>(buf.data()), &size);
    }
    if (rc != NO_ERROR)
        return out;

    for (auto *a = reinterpret_cast<IP_ADAPTER_ADDRESSES *>(buf.data()); a; a = a->Next) {
        if (a->OperStatus != IfOperStatusUp || a->IfType == IF_TYPE_SOFTWARE_LOOPBACK ||
            (a->Flags & IP_ADAPTER_NO_MULTICAST))
            continue;
        for (auto *u = a->FirstUnicastAddress; u; u = u->Next) {
            if (!u->Address.lpSockaddr || u->Address.lpSockaddr->sa_family != AF_INET)
                continue;
            add_address(out, reinterpret_cast<sockaddr_in *>(u->Address.lpSockaddr)->sin_addr);
        }
    }
#else
    ifaddrs *list = nullptr;
    if (getifaddrs(&list) != 0)
        return out;
    for (ifaddrs *a = list; a; a = a->ifa_next) {
        if (!a->ifa_addr || a->ifa_addr->sa_family != AF_INET)
            continue;
        const unsigned int want = IFF_UP | IFF_MULTICAST;
        if ((a->ifa_flags & want) != want || (a->ifa_flags & IFF_LOOPBACK))
            continue;
        add_address(out, reinterpret_cast<sockaddr_in *>(a->ifa_addr)->sin_addr);
    }
    freeifaddrs(list);
#endif
    return out;
}

}
