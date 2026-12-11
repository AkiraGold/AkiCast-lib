#pragma once

#include "bytes.hpp"

#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace akicast::discovery {

constexpr uint16_t kTypeA = 1;
constexpr uint16_t kTypePtr = 12;
constexpr uint16_t kTypeTxt = 16;
constexpr uint16_t kTypeSrv = 33;
constexpr uint16_t kTypeAny = 255;

struct Record {
    std::string name;
    uint16_t type = 0;
    std::string target;
    uint16_t port = 0;
    std::string ipv4;
    std::map<std::string, std::string> txt; /* keys lowercased */
};

Bytes build_query(const std::vector<std::pair<std::string, uint16_t>> &questions);

/* false on a malformed packet or a non-response; out is cleared in that case */
bool parse_response(const Bytes &packet, std::vector<Record> &out);

}
