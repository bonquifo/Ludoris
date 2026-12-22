# Development environment

Probed 2026-12-21 on the development machine.

| Item | Value |
|---|---|
| OS | Windows 11 Home, build 26300 (x64) |
| CPU | AMD Ryzen 9 9950X (16C/32T) |
| RAM | 125.6 GiB |
| GPUs | NVIDIA GeForce RTX 5090 (32 GiB, driver 621.47) and an AMD Radeon integrated GPU |
| Storage | 3x NVMe SSD |
| Display | 2560x1440 primary |
| Privileges | Administrators member, UAC-filtered (non-elevated); not in Performance Log Users |
| Visual Studio | 2026 Community 18.3.11505 (MSVC 14.50.35717), also VS 2022 17.14 (unused) |
| CMake | 4.4.2 |
| Ninja | 1.12.1 (bundled with VS) |
| vcpkg | tool 2026-11-30, registry pinned to `vcpkg-pin.txt` |
| Windows SDK | 10.0.26100.0 |
| Git / GitHub CLI | 2.53.0 / 2.96.0 |
| Python | 3.11.9 (dev tooling only; never used at runtime) |

## Installed for this project (pre-authorized by the project owner)
Record every tool installed on this machine here with version, source and date.

| Tool | Version | Source | Date | Purpose |
|---|---|---|---|---|
| (none yet) | | | | |

## Reproducing the build
```
powershell -File tools\bootstrap.ps1            # vcpkg checkout at the pin + PresentMon 2.6.1 (hash-verified)
powershell -File tools\build.ps1 -Preset x64-release
powershell -File tools\test.ps1 -Preset x64-release -Suite fast
```
