#include "akicast.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

static void on_device(const akicast_device *d, void *)
{
    std::printf("%-14s %-15s %-5u %-18s %s\n", d->id, d->host, d->port, d->model, d->name);
}

int main(int argc, char **argv)
{
    uint32_t timeout_ms = 3000;
    for (int i = 1; i < argc; ++i) {
        if (!std::strcmp(argv[i], "--timeout") && i + 1 < argc) {
            timeout_ms = static_cast<uint32_t>(std::strtoul(argv[++i], nullptr, 10));
        } else {
            std::fprintf(stderr, "Usage: %s [--timeout MS]\n", argv[0]);
            return std::strcmp(argv[i], "--help") == 0 ? 0 : 2;
        }
    }

    const int n = akicast_discover(timeout_ms, on_device, nullptr);
    if (n < 0) {
        std::fprintf(stderr, "discovery failed\n");
        return 1;
    }
    std::printf("%d device(s)\n", n);
    return 0;
}
