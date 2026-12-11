#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace akicast::discovery {

struct Device {
    std::string id;
    std::string name;
    std::string host;
    uint16_t port = 0;
    std::string model;
};

/* Blocking one-shot scan. Returns false only if no socket could be opened. */
bool scan(uint32_t timeout_ms, std::vector<Device> &out);

}
