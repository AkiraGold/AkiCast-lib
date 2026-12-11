#pragma once

#include <string>
#include <vector>

namespace akicast::net {

/* up, multicast-capable, non-loopback, non-link-local IPv4 addresses */
std::vector<std::string> local_ipv4_addresses();

}
