# AkiCast-lib

AirPlay 2 sender library with a C ABI. Hosts push interleaved PCM; the library owns pairing, RTSP, encryption, and paced ALAC/RTP.

Pair once, then stream 44.1 kHz stereo s16le to HomePods and other AirPlay 2 receivers. Capture and UI stay in the host app.

## What it does

- Blocking AirPlay 2 handshake (transient pair-setup, encrypted SETUP / SETPEERS / RECORD)
- Paced ALAC/RTP at 44.1 kHz stereo s16le (352-frame packets)
- Latency: fixed ms (applied live, debounced) or auto (~100 ms start; steps up only on sustained real underruns, during silence)
- Sender-side clock slew so capture drift does not click every few seconds
- Timing thread (NTP), control-port retransmit replies, RTSP keep-alive
- Volume set/get (including changes made on the receiver)
- Optional IPv4 mDNS discovery (`akicast_discover`) and event callback
- CLI tools: `akicast_sine`, `akicast_discover`

## Stack

- **Language:** C++20 core, C ABI (`include/akicast.h`)
- **Build:** CMake 3.19+
- **Crypto:** OpenSSL 3 (ChaCha20-Poly1305, Ed25519, X25519, SRP-6a)
- **Net:** BSD sockets / Winsock

## Setup

Needs CMake ≥ 3.19, OpenSSL 3, and a reachable AirPlay 2 receiver for a live smoke test.

```bash
git clone https://github.com/AkiraGold/AkiCast-lib.git
cd AkiCast-lib

cmake -S . -B build -DCMAKE_BUILD_TYPE=Release \
  -DOPENSSL_ROOT_DIR=/opt/homebrew/opt/openssl@3
cmake --build build -j
```

On macOS, Homebrew OpenSSL is typical (`/opt/homebrew/opt/openssl@3` or `/usr/local/opt/openssl@3`).

On Windows, use vcpkg OpenSSL and allow inbound UDP for your host executable — see [docs/WINDOWS.md](docs/WINDOWS.md). Without a firewall rule, streaming stalls with an RTSP timeout.

CMake options: `AKICAST_BUILD_TOOLS`, `AKICAST_BUILD_TESTS`, `AKICAST_BUILD_SHARED`.

## Scripts

```bash
./build/akicast_crypto_smoke
./build/akicast_bplist_test
./build/akicast_dns_test
./build/akicast_pcm_ring_test
./build/akicast_pcm_resampler_test
./build/akicast_volume_test
./build/akicast_discover --timeout 3000
./build/akicast_sine --host <receiver> --port 7000 --seconds 10
./build/akicast_sine --host <receiver> --port 7000 --seconds 10 --latency 100
```

`AKICAST_DEBUG=1` logs handshake / underrun / retransmit / auto-latency.

## API

Output PCM is interleaved s16le, 2 ch, 44100 Hz. The legacy `akicast_push_pcm` accepts only that rate and cannot infer a different rate from sample values. For a single input stream, pass the actual rate to `akicast_push_pcm_rate`; the library resamples and pushes it. Applications mixing independent inputs should create one `akicast_resampler` per source and convert each float stream to 44100 Hz before mixing. Each resampler preserves its own phase; its output buffer is borrowed until the next call or destruction. Full types and comments: [`include/akicast.h`](include/akicast.h).

```c
void akicast_config_init(akicast_config *);          /* defaults; set on_event / timeouts as needed */
akicast_ctx *akicast_create(const akicast_config *);
void akicast_destroy(akicast_ctx *);

int  akicast_connect(akicast_ctx *, const char *host, uint16_t port);  /* blocks until playing or fail */
void akicast_disconnect(akicast_ctx *);              /* also aborts a blocked connect */
int  akicast_is_connected(const akicast_ctx *);

int  akicast_push_pcm(akicast_ctx *, const int16_t *interleaved, size_t frames);
int  akicast_push_pcm_rate(akicast_ctx *, const int16_t *interleaved, size_t frames,
                           uint32_t input_sample_rate);
akicast_resampler *akicast_resampler_create(uint32_t input_sample_rate);
int  akicast_resampler_process_f32(akicast_resampler *, const float *interleaved, size_t frames,
                                   const float **output, size_t *output_frames);
void akicast_resampler_destroy(akicast_resampler *);
int  akicast_get_stats(const akicast_ctx *, akicast_stats *);  /* queue depth + lifetime counters */

void akicast_set_volume(akicast_ctx *, int volume_0_100);      /* queued; non-blocking */
int  akicast_get_volume(const akicast_ctx *);                  /* last receiver value, or -1 */

void akicast_set_latency_ms(akicast_ctx *, uint32_t ms);       /* fixed; applied live after ~0.25 s */
void akicast_set_latency_auto(akicast_ctx *);                  /* ~100 ms; steps up only on sustained trouble */
uint32_t akicast_get_latency_ms(const akicast_ctx *);          /* effective session latency */

int  akicast_discover(uint32_t timeout_ms, akicast_discover_fn, void *user);  /* blocking LAN scan */
const char *akicast_version(void);
```

**Notes**

- Discovery is a blocking LAN scan — call it off the UI thread; copy results in the callback. A result is not a guarantee the receiver accepts AirPlay 2 audio.
- `akicast_set_volume` queues a change. The library polls volume periodically; it does not change receiver volume unless asked.
- `akicast_config.connect_timeout_ms` bounds the whole connect (0 = 30s default).

## Layout

```text
include/akicast.h     C ABI
src/airplay/          RTSP + RTP client
src/homekit/          pairing, bplist, credentials
src/crypto/           ed25519 / x25519
src/net/              BSD TCP/UDP
src/discovery/        mDNS receiver scan
src/context.*         ring buffer + paced sender thread
tools/                sine + discover CLIs
tests/                crypto, bplist, dns, pcm ring, volume
docs/WINDOWS.md
CMakeLists.txt
```

## License

All rights reserved.
