#pragma once

#include <algorithm>
#include <cmath>
#include <locale>
#include <sstream>
#include <string>

namespace akicast::airplay {

inline std::string volume_parameter(int volume)
{
    const double db = volume == 0 ? -144.0 : -30.0 * (100 - volume) / 100;
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << "volume: " << std::fixed << db << "\r\n";
    return out.str();
}

inline int parse_volume_parameter(const std::string &body)
{
    std::istringstream input(body);
    for (std::string line; std::getline(input, line);) {
        const auto colon = line.find(':');
        if (colon == std::string::npos)
            continue;
        const auto key = line.substr(0, colon);
        if (!key.starts_with("volume") || key.find_last_not_of(" \t") != 5)
            continue;
        std::istringstream value(line.substr(colon + 1));
        value.imbue(std::locale::classic());
        double db;
        if (!(value >> db) || !std::isfinite(db) || !(value >> std::ws).eof())
            return -1;
        return static_cast<int>(std::lround(100 + std::clamp(db, -30.0, 0.0) * 100 / 30));
    }
    return -1;
}

}
