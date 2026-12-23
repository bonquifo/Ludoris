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
| REA (`rea-agents`), trimmed to what its two file readers load | 7.1.0 | MIT | https://github.com/morluto/rea | `tools\bootstrap-rea.ps1`, SHA-512 pinned in `third_party/rea/rea.lock.json`; files listed with SHA-256 in `third_party/rea/files.txt` | yes (`collectors\REA\package\`) |
| Node.js | 24.24.0 | MIT, with the third-party licences in its `LICENSE` | https://nodejs.org | `tools\bootstrap-rea.ps1`, SHA-256 of archive and `node.exe` pinned in the same lock file | yes (`collectors\REA\node.exe`, `NODE_LICENSE.txt`) |
| Qt 6 (`qtbase`, `qtsvg`) | 6.12.x LTS | LGPL-3.0 | https://www.qt.io | vcpkg, UI phase only | yes (dynamic DLLs; LGPL source offer required) |

## Notes
- **PresentMon** is Authenticode-signed by Intel Corporation; the signature was verified locally on 2026-12-21 (`Get-AuthenticodeSignature`: Valid). The GitHub-computed SHA-256 digest is recorded in the lock file because upstream publishes no checksum file.
- **NVML**: not redistributed. `nvml.dll` is loaded from the user's installed NVIDIA driver only. Ludoris declares its own prototypes transcribed from NVIDIA's public API documentation in `src/inventory/nvml/nvml_api.h`; the NVIDIA header notice (disclaimer and U.S. Government End Users notice) is reproduced there.
- **REA** ships as published: no file is changed, only those its `inspect-managed-members` and `inspect-il2cpp-metadata` commands do not load are left out (`tools\trim-rea.ps1`). The JavaScript libraries it needs are part of the package (MIT, ISC, BSD-3-Clause and Apache-2.0; `@bufbuild/protobuf` is Apache-2.0 and BSD-3-Clause). None is GPL or LGPL and none asks for a source offer. `@bufbuild/protobuf` and `saxes` have no licence file in their own folders; their texts are in `package\licenses\npm-runtime-notices.txt`. REA's `licenses\` folder is shipped whole, so it also names components (frida, Ghidra, a native addon) that Ludoris does not include.
- **Node.js** is the official unmodified `node.exe`. The GPL texts in its `LICENSE` cover build scripts of ICU (with the Autoconf exception), not the program.
- **Ghidra** (optional, user-installed, Apache-2.0) and a JDK are never bundled or installed by Ludoris.
- **Qt Charts / Qt Graphs** are intentionally not used (GPL or commercial licensing); charts are custom `QPainter` widgets.
- **Qt LGPL obligations** (UI phase): ship the LGPL text and a notice, offer the complete corresponding Qt source (URL and hash of the pinned archive), keep Qt as replaceable DLLs, and include the qtbase third-party notices.
