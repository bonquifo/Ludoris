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
| Eclipse Temurin JDK | 25.0.5+1 (LTS) | Adoptium release ZIP `OpenJDK25U-jdk_x64_windows_hotspot_25.0.5.1_2.zip`, SHA-256 `849d380ab0a64d9098e7d3a2de28beb73841c3b255c8284f019ccd8748c5eb5b` verified against the Adoptium API; extracted to `C:\Tools\jdk-25` (user-level ZIP instead of the MSI/winget package, which would need UAC) | 2026-12-21 | Runs Ghidra 12.2 for the optional deep inspection (B2.8) |
| Ghidra | 12.2 (build 20261016) | Official GitHub release ZIP `ghidra_12.2_PUBLIC_20261016.zip`, SHA-256 `2c2cd776db3c1f6a097ba418922378ac3649cadd5e844a6f5f088ae628a7be67` (from the release notes) verified before extraction; extracted to `C:\Tools\ghidra_12.2_PUBLIC` | 2026-12-21 | Deep inspection adapter and its `deep_real` tests (B2.8), and the full copy the shipped one is compared against. Since 2026-12-24 `tools\bootstrap-ghidra.ps1` also fetches the pinned copies that ship (D-10) |

Downloaded into the repository's ignored `external\` folder by `tools\bootstrap-rea.ps1`, not installed on the machine
(2026-12-23): REA (`rea-agents`) 7.1.0 and Node.js 24.24.0 win-x64, pinned in `third_party/rea/rea.lock.json`.
NVAPI headers (commit 51e5aae4, MIT) are downloaded into the ignored `external\nvapi\` by `tools\bootstrap.ps1`
(2026-12-29), pinned per file in `third_party/nvapi/nvapi.lock.json`.
`tools\build-unity-fixture.ps1` needs a Unity 6000.0.58f2 editor with Windows IL2CPP support, which was already on this
machine; its builds are only read by tests, never started.

## Reproducing the build
```
powershell -File tools\bootstrap.ps1            # vcpkg at the pin, PresentMon 2.6.1, REA + Node.js (hash-verified)
# Desktop presets only: vcpkg also builds Qt 6.12.1 (qtbase with widgets, png, jpeg; qtsvg; qtshadertools) on first
# configure. qtshadertools is used only for its qsb tool, which compiles the 3D drawing's shaders (GLSL to HLSL) at
# build time; no file of it is linked or shipped. It is offered under LGPL 3, like the rest of Qt used here.
# The binary cache it leaves in external\vcpkg-binary-cache\ is local only and ignored by git.
powershell -File tools\build.ps1 -Preset x64-release
powershell -File tools\test.ps1 -Preset x64-release -Suite fast
```
