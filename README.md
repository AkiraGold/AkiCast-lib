# AkiCast-lib

AirPlay 2 sender library with a C ABI. Hosts push interleaved PCM; the library owns pairing, RTSP, encryption, and paced ALAC/RTP.

## What it does

- Blocking AirPlay 2 handshake (transient pair-setup, encrypted SETUP / SETPEERS / RECORD)
- Paced ALAC/RTP streaming at 44.1 kHz stereo s16le (352-frame packets)
- Latency: fixed milliseconds from the host, or auto raise/lower from underruns and retransmits (default auto, ~100 ms start, ~32–2000 ms band)
- Timing thread (NTP), control-port retransmit replies, RTSP keep-alive
- Set receiver volume and read it back, including changes made on the receiver
- Optional IPv4 mDNS discovery via `akicast_discover()`
- Smoke tool: `akicast_sine` (sine tone against a real receiver)

## Stack

- **Language:** C++20 core, C ABI (`include/akicast.h`)
- **Build:** CMake 3.19+
- **Crypto:** OpenSSL 3 (ChaCha20-Poly1305, Ed25519, X25519, SRP-6a)
- **Net:** BSD sockets / Winsock

## Setup

Needs:

- CMake ≥ 3.19
- OpenSSL 3
- A reachable AirPlay 2 receiver for a live smoke test (Apple TV / HomePod / …)

```bash
git clone https://github.com/AkiraGold/AkiCast-lib.git
cd AkiCast-lib

cmake -S . -B build -DCMAKE_BUILD_TYPE=Release \
  -DOPENSSL_ROOT_DIR=/opt/homebrew/opt/openssl@3
cmake --build build -j

./build/akicast_crypto_smoke
./build/akicast_bplist_test
./build/akicast_dns_test
./build/akicast_discover --timeout 3000
./build/akicast_sine --host <receiver> --port 7000 --seconds 10
```

On macOS, Homebrew OpenSSL is typical (`/opt/homebrew/opt/openssl@3` or `/usr/local/opt/openssl@3`). A portable CMake tarball can be dropped under `tools/cmake/` (gitignored); system `cmake` works fine.

On Windows, build with vcpkg OpenSSL and allow inbound UDP for your host executable through Windows Firewall. Without this, streaming stalls with an RTSP timeout. See [docs/WINDOWS.md](docs/WINDOWS.md).

PCM contract: interleaved s16le, 2 channels, 44100 Hz. Capture and UI stay in the host.

Discovery is a blocking LAN scan. Call it on a worker thread in GUI apps and copy results inside the callback. Use the reported `host` and `port` to connect, or supply a known address directly. A discovery result is not a guarantee that the receiver accepts AirPlay 2 audio.

`akicast_set_volume()` queues a change. `akicast_get_volume()` returns the latest receiver-reported value without blocking, or `-1` until the receiver reports a value. The library polls every 2.5 seconds and after a set; it leaves the receiver's volume alone unless the app requests a change.

Use `akicast_get_stats()` to inspect PCM queue depth and cumulative accepted frames, dropped frames, and underruns. The sine tool prints these counters after streaming.

```c
akicast_ctx *akicast_create(const akicast_config *);
int  akicast_connect(akicast_ctx *, const char *host, uint16_t port);
int  akicast_push_pcm(akicast_ctx *, const int16_t *interleaved, size_t frames);
void akicast_set_volume(akicast_ctx *, int volume_0_100);
int  akicast_get_volume(const akicast_ctx *);
void akicast_set_latency_ms(akicast_ctx *, uint32_t latency_ms);
void akicast_set_latency_auto(akicast_ctx *);
uint32_t akicast_get_latency_ms(const akicast_ctx *);
void akicast_disconnect(akicast_ctx *);
void akicast_destroy(akicast_ctx *);
```

`akicast_set_latency_ms()` pins a fixed delay. `akicast_set_latency_auto()` adapts from underruns and retransmit pressure (keeps the current effective value as the baseline). New contexts start in auto.

Set `AKICAST_DEBUG=1` for handshake / underrun / retransmit / auto-latency logs.

## Scripts

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j

./build/akicast_crypto_smoke
./build/akicast_bplist_test
./build/akicast_volume_test
./build/akicast_sine --host 10.0.0.13 --port 7000 --seconds 10
./build/akicast_sine --host 10.0.0.13 --port 7000 --seconds 10 --latency 100
```

CMake options: `AKICAST_BUILD_TOOLS`, `AKICAST_BUILD_TESTS`, `AKICAST_BUILD_SHARED`.

## Layout

```text
include/akicast.h     C ABI
src/airplay/          RTSP + RTP client
src/homekit/          pairing, bplist, credentials
src/crypto/           ed25519 / x25519
src/net/              BSD TCP/UDP
src/discovery/        mDNS receiver scan
src/context.*         ring buffer + paced sender thread
tools/sine_cli.cpp    440 Hz smoke CLI
tests/                crypto + bplist smoke tests
CMakeLists.txt
```

## License

All rights reserved.
