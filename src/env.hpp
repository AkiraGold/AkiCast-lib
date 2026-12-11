#pragma once

#include <cstdlib>
#include <string>

namespace akicast {

inline std::string env_value(const char *name)
{
#ifdef _WIN32
    char *buf = nullptr;
    size_t len = 0;
    std::string out;
    if (_dupenv_s(&buf, &len, name) == 0 && buf)
        out = buf;
    std::free(buf);
    return out;
#else
    const char *v = std::getenv(name);
    return v ? v : "";
#endif
}

}
