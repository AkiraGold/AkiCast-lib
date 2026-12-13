# Windows setup

Tested on Windows 11 with Visual Studio (2026 Community), CMake, Ninja, and vcpkg OpenSSL.

## Build

In a PowerShell window (run from the repo root):

```powershell
git clone https://github.com/microsoft/vcpkg C:\vcpkg
C:\vcpkg\bootstrap-vcpkg.bat -disableMetrics
C:\vcpkg\vcpkg.exe install openssl:x64-windows

cmake -S . -B build -DCMAKE_TOOLCHAIN_FILE=C:/vcpkg/scripts/buildsystems/vcpkg.cmake -DVCPKG_TARGET_TRIPLET=x64-windows
cmake --build build --config Release
```

Copy the OpenSSL runtime next to the executables, or add it to `PATH`:

```powershell
$env:PATH = 'C:\vcpkg\installed\x64-windows\bin;' + $env:PATH
```

## Firewall (required for streaming)

The receiver sends timing and control UDP packets back to the host. Windows Firewall blocks unsolicited inbound UDP by default, and the AirPlay handshake stalls with `RTSP timeout` once it gets past `SETUP2`.

Allow the host executable through the firewall. Run this in an **Administrator** PowerShell, using the path to your own executable:

```powershell
New-NetFirewallRule -DisplayName 'AkiCast host (UDP in)' -Direction Inbound `
  -Program 'C:\path\to\your\host.exe' -Protocol UDP -Action Allow -Profile Private
```

Or in the GUI: **Windows Security → Firewall & network protection → Allow an app through firewall**, then tick the app for Private networks.

Repeat this for each executable that links `akicast`, such as `akicast_sine.exe` while testing.

## Smoke test

```powershell
cd build\Release
.\akicast_dns_test.exe
.\akicast_discover.exe --timeout 3000
.\akicast_sine.exe --host <receiver-ip> --port 7000 --seconds 10
.\akicast_sine.exe --host <receiver-ip> --port 7000 --seconds 10 --latency 100
```

Discovery uses IPv4 mDNS and does not require Bonjour. If the scan is empty, check that the receiver is on the same LAN and that the network allows multicast.
