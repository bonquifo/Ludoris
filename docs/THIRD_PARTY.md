# Third-party components

Versions are pinned by `vcpkg.json` (`builtin-baseline`) and `vcpkg-pin.txt`. Nothing here is needed at runtime except what ships in the package (see "Shipped").

| Component | Version | License | Source | Obtained how | Shipped |
|---|---|---|---|---|---|
| SQLite (`sqlite3`) | 3.55.0 | Public domain (blessing) | https://sqlite.org | vcpkg | yes (DLL) |
| nlohmann/json | 3.12.0 | MIT | https://github.com/nlohmann/json | vcpkg | header-only (compiled in) |
| CLI11 | 2.7.2 | BSD-3-Clause | https://github.com/CLIUtils/CLI11 | vcpkg | header-only (compiled in) |
| vincentlaucsb csv-parser | 5.3.0 | MIT | https://github.com/vincentlaucsb/csv-parser | vcpkg | compiled in |
| GoogleTest | 1.18.0 | BSD-3-Clause | https://github.com/google/googletest | vcpkg (tests only) | no |
| PresentMon console | 2.6.1 | MIT (Intel) | https://github.com/GameTechDev/PresentMon | `tools\bootstrap.ps1`, SHA-256 pinned in `third_party/presentmon/presentmon.lock.json` | yes (`collectors\PresentMon\`, with LICENSE and THIRD_PARTY) |
| Qt 6 (`qtbase`, `qtsvg`) | 6.12.x LTS | LGPL-3.0 | https://www.qt.io | vcpkg, UI phase only | yes (dynamic DLLs; LGPL source offer required) |

## Notes
- **PresentMon** is Authenticode-signed by Intel Corporation; the signature was verified locally on 2026-12-21 (`Get-AuthenticodeSignature`: Valid). The GitHub-computed SHA-256 digest is recorded in the lock file because upstream publishes no checksum file.
- **NVML**: not redistributed. `nvml.dll` is loaded from the user's installed NVIDIA driver only. Ludoris declares its own prototypes transcribed from NVIDIA's public API documentation in `src/inventory/nvml/nvml_api.h`; the NVIDIA header notice (disclaimer and U.S. Government End Users notice) is reproduced there.
- **Ghidra** (optional, user-installed, Apache-2.0) and a JDK are never bundled or installed by Ludoris.
- **Qt Charts / Qt Graphs** are intentionally not used (GPL or commercial licensing); charts are custom `QPainter` widgets.
- **Qt LGPL obligations** (UI phase): ship the LGPL text and a notice, offer the complete corresponding Qt source (URL and hash of the pinned archive), keep Qt as replaceable DLLs, and include the qtbase third-party notices.
