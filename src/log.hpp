#pragma once

#include "env.hpp"

#include <cstdarg>
#include <cstdio>

namespace akicast {

inline bool debug_enabled()
{
    static const bool on = !env_value("AKICAST_DEBUG").empty();
    return on;
}

#if defined(__GNUC__) || defined(__clang__)
__attribute__((format(printf, 1, 2)))
#endif
inline void debug_log(const char *fmt, ...)
{
    if (!debug_enabled())
        return;
    std::fputs("[akicast] ", stderr);
    va_list ap;
    va_start(ap, fmt);
    std::vfprintf(stderr, fmt, ap);
    va_end(ap);
    std::fputc('\n', stderr);
}

}
