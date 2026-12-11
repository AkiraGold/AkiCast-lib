#include "airplay/volume.hpp"
#include "akicast.h"

#include <cstdio>

using akicast::airplay::parse_volume_parameter;
using akicast::airplay::volume_parameter;

#define CHECK(expr) do { if (!(expr)) { std::fprintf(stderr, "FAIL: %s\n", #expr); return 1; } } while (0)

int main()
{
    for (int volume = 0; volume <= 100; ++volume)
        CHECK(parse_volume_parameter(volume_parameter(volume)) == volume);

    CHECK(volume_parameter(0) == "volume: -144.000000\r\n");
    CHECK(parse_volume_parameter("progress: 1/2/3\r\nvolume \t: -15\r\n") == 50);
    CHECK(parse_volume_parameter("volume: 3.0\r\n") == 100);
    CHECK(parse_volume_parameter("volume: -31\r\n") == 0);
    CHECK(parse_volume_parameter("volume: -15junk\r\n") == -1);
    CHECK(parse_volume_parameter("volume: nan\r\n") == -1);
    CHECK(parse_volume_parameter("x-volume: -15\r\n") == -1);
    CHECK(parse_volume_parameter("") == -1);
    CHECK(akicast_get_volume(nullptr) == -1);
    akicast_ctx *ctx = akicast_create(nullptr);
    CHECK(ctx != nullptr);
    akicast_set_volume(ctx, 50);
    const int volume = akicast_get_volume(ctx);
    akicast_destroy(ctx);
    CHECK(volume == -1);
    std::puts("all volume checks passed");
}
