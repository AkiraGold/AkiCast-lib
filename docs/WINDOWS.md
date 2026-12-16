# Windows setup

Tested on Windows 11 with Visual Studio, CMake, Ninja, and vcpkg OpenSSL.

## Build

From the repo root (PowerShell):

```powershell
git clone https://github.com/microsoft/vcpkg C:\vcpkg
C:\vcpkg\bootstrap-vcpkg.bat -disableMetrics
C:\vcpkg\vcpkg.exe install openssl:x64-windows

cmake -S . -B build `
  -DCMAKE_TOOLCHAIN_FILE=C:/vcpkg/scripts/buildsystems/vcpkg.cmake `
  -DVCPKG_TARGET_TRIPLET=x64-windows
cmake --build build --config Release
```

Put OpenSSL DLLs on `PATH`, or copy them next to the executables:

```powershell
$env:PATH = 'C:\vcpkg\installed\x64-windows\bin;' + $env:PATH
```

## Firewall (required for streaming)

The library binds UDP sockets for audio, control, and timing (`INADDR_ANY`) before SETUP. The receiver then sends timing/control UDP back to those ports.

Windows Firewall blocks that inbound UDP by default. Binding those sockets does **not** bring up the usual **Allow access?** dialog (verified on Windows 11). Without a rule, the handshake stalls with `RTSP timeout` after `SETUP2`.

**AkiCast Win** asks on launch: if no inbound allow rule exists for the running exe, it shows a UAC prompt and adds a UDP allow rule named `AkiCast`.

For other hosts / `akicast_sine`, add a rule once (Administrator PowerShell):

```powershell
New-NetFirewallRule -DisplayName 'AkiCast host (UDP in)' -Direction Inbound `
  -Program 'C:\path\to\your\host.exe' -Protocol UDP -Action Allow -Profile Private
```

Or: **Windows Security → Firewall & network protection → Allow an app through firewall** → tick the app for Private networks.

## Smoke test

```powershell
cd build\Release
.\akicast_crypto_smoke.exe
.\akicast_bplist_test.exe
.\akicast_dns_test.exe
.\akicast_pcm_ring_test.exe
.\akicast_volume_test.exe
.\akicast_discover.exe --timeout 3000
.\akicast_sine.exe --host <receiver-ip> --port 7000 --seconds 10
.\akicast_sine.exe --host <receiver-ip> --port 7000 --seconds 10 --latency 100
```

Discovery is IPv4 mDNS (no Bonjour). Empty scan → same LAN / multicast allowed?
