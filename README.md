# AkiCast lib

Qt-free C++20 AirPlay 2 sender core with a C ABI. Hosts push PCM; the library owns protocol, encrypt, and RTP.

**Status:** crypto/homekit + RTSP/RTP client wired through the C ABI. `akicast_connect` runs a blocking handshake (pair-setup / pair-verify / SETUP / RECORD). `akicast_push_pcm` drains 352-frame ALAC RTP packets.

## Layout

```
include/akicast.h     C ABI
src/airplay/          RTSP + RTP client
src/homekit/          pairing, bplist, credentials
src/crypto/           ed25519 / x25519
src/net/              BSD TCP/UDP
tools/sine_cli.cpp    440 Hz smoke (needs a reachable receiver for connect)
```

## Build

Portable CMake is vendored under `tools/cmake/`. OpenSSL 3 via Homebrew:

```bash
./tools/cmake/cmake -S . -B build -DCMAKE_BUILD_TYPE=Release \
  -DOPENSSL_ROOT_DIR=/opt/homebrew/opt/openssl@3
./tools/cmake/cmake --build build -j
./build/akicast_crypto_smoke
```

## Still open / shortcuts

- No heartbeat or volume-poll timers (send from host if needed)
- No background I/O thread — handshake blocks; timing replies polled on push
- FairPlay key path mostly unused (transient pair-setup is the default)
- Windows sockets not ported yet (POSIX only)

## API

```c
akicast_ctx *akicast_create(const akicast_config *);
int  akicast_connect(akicast_ctx *, const char *host, uint16_t port);
int  akicast_push_pcm(akicast_ctx *, const int16_t *interleaved, size_t frames);
void akicast_set_volume(akicast_ctx *, int 0_100);
void akicast_set_latency_mode(akicast_ctx *, int mode);
void akicast_disconnect(akicast_ctx *);
void akicast_destroy(akicast_ctx *);
```

PCM: s16le interleaved stereo @ 44100 Hz. Capture/UI stay in the host.

Reference implementation (Qt app): sibling `AkiCast` under `Code/CPP`.
