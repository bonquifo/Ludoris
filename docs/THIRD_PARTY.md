# Third-party components

Versions are pinned by `vcpkg.json` (`builtin-baseline`) and `vcpkg-pin.txt`. Nothing here is needed at runtime except what ships in the package (see "Shipped").

| Component | Version | License | Source | Obtained how | Shipped |
|---|---|---|---|---|---|
| SQLite (`sqlite3`) | 3.55.0 | Public domain (blessing) | https://sqlite.org | vcpkg | yes (DLL) |
| zlib | 1.3.x | Zlib | https://zlib.net | vcpkg | yes (DLL) |
| nlohmann/json | 3.12.0 | MIT | https://github.com/nlohmann/json | vcpkg | header-only (compiled in) |
| CLI11 | 2.7.2 | BSD-3-Clause | https://github.com/CLIUtils/CLI11 | vcpkg | header-only (compiled in) |
| vincentlaucsb csv-parser | 5.3.0 | MIT | https://github.com/vincentlaucsb/csv-parser | vcpkg | compiled in |
| GoogleTest | 1.18.0 | BSD-3-Clause | https://github.com/google/googletest | vcpkg (tests only) | no |
| PresentMon console | 2.6.1 | MIT (Intel) | https://github.com/GameTechDev/PresentMon | `tools\bootstrap.ps1`, SHA-256 pinned in `third_party/presentmon/presentmon.lock.json` | yes (`collectors\PresentMon\`, with LICENSE and THIRD_PARTY) |
| REA (`rea-agents`), trimmed to what its two file readers load | 7.1.0 | MIT | https://github.com/morluto/rea | `tools\bootstrap-rea.ps1`, SHA-512 pinned in `third_party/rea/rea.lock.json`; files listed with SHA-256 in `third_party/rea/files.txt` | yes (`collectors\REA\package\`) |
| Node.js | 24.24.0 | MIT, with the third-party licences in its `LICENSE` | https://nodejs.org | `tools\bootstrap-rea.ps1`, SHA-256 of archive and `node.exe` pinned in the same lock file | yes (`collectors\REA\node.exe`, `NODE_LICENSE.txt`) |
| NVIDIA NVAPI headers | commit 51e5aae4 | MIT (NVIDIA), checked 2026-12-29 | https://github.com/NVIDIA/nvapi | `tools\bootstrap.ps1`, SHA-256 pinned per file in `third_party/nvapi/nvapi.lock.json` (ignored `external\nvapi\`) | no (headers only; `nvapi64.dll` is the installed driver's) |
| Processor figures, `data/processors.csv` (extracted from Wikipedia) | pages and revisions named in each row | CC BY-SA 4.0 | https://en.wikipedia.org (lists of Intel and AMD processors) | `tools\hardware-table\update.ps1`, at development time only | yes (`data\processors.csv`, a separate data file) |
| Qt 6 (`qtbase`, `qtsvg`) | 6.12.x LTS | LGPL-3.0 | https://www.qt.io | vcpkg, UI phase only | yes (dynamic DLLs; LGPL source offer required) |

## Notes
- **Processor figures** are a database adapted from Wikipedia, so `data/processors.csv` itself stays under CC BY-SA 4.0 (it is not compiled into the program, and Ludoris's own code is unaffected). The file's header states the licence and that the tables were extracted and normalised. Manufacturers' sites are not used as a source. The figures give context (rated clock, power, memory speed); none of them is used to produce a frame rate.
- **PresentMon** is Authenticode-signed by Intel Corporation; the signature was verified locally on 2026-12-21 (`Get-AuthenticodeSignature`: Valid). The GitHub-computed SHA-256 digest is recorded in the lock file because upstream publishes no checksum file.
- **NVML**: not redistributed. `nvml.dll` is loaded from the user's installed NVIDIA driver only. Ludoris declares its own prototypes transcribed from NVIDIA's public API documentation in `src/inventory/nvml/nvml_api.h`; the NVIDIA header notice (disclaimer and U.S. Government End Users notice) is reproduced there.
- **NVAPI**: the SDK is MIT-licensed (its `License.txt` and the header notices), which allows use and distribution with the notice kept. Ludoris compiles against the headers, links no NVIDIA library, loads `nvapi64.dll` from System32 only, and only reads driver profiles (it never creates, changes or saves one). The headers are not committed or shipped.
- **REA** ships as published: no file is changed, only those its `inspect-managed-members` and `inspect-il2cpp-metadata` commands do not load are left out (`tools\trim-rea.ps1`). The JavaScript libraries it needs are part of the package (MIT, ISC, BSD-3-Clause and Apache-2.0; `@bufbuild/protobuf` is Apache-2.0 and BSD-3-Clause). None is GPL or LGPL and none asks for a source offer. `@bufbuild/protobuf` and `saxes` have no licence file in their own folders; their texts are in `package\licenses\npm-runtime-notices.txt`. REA's `licenses\` folder is shipped whole, so it also names components (frida, Ghidra, a native addon) that Ludoris does not include.
- **Node.js** is the official unmodified `node.exe`. The GPL texts in its `LICENSE` cover build scripts of ICU (with the Autoconf exception), not the program.
- **Ghidra 12.2** (Apache-2.0 plus the licences in each module's `Module.manifest`) and **Eclipse Temurin JDK 25.0.5** (GPL-2.0 with the Classpath Exception) ship in `collectors\Ghidra` and `collectors\Java` (user decision 2026-12-24). Pins are in `third_party\ghidra\ghidra.lock.json`, what is left out in `exclude.txt`, and every shipped file's hash in `files.txt`; no file is changed. Ghidra's GPL-licensed `GPL\` directory is left out. Ghidra's graph library JGraphT is dual-licensed (LGPL-2.1 or EPL-2.0) and is used under EPL-2.0.
- **Source to offer:** publishing the ZIP obliges the publisher to offer the source of the two GPL parts beside it: the JDK (`OpenJDK25U-jdk-sources_25.0.5.1_2.tar.gz`) and JavaHelp, which Ghidra needs to start (`javahelp-2.0.05-sources.jar`). `tools\package.ps1` puts both next to the ZIP.
- **Qt Charts / Qt Graphs** are intentionally not used (GPL or commercial licensing); charts are custom `QPainter` widgets.
- **Qt LGPL obligations** (UI phase): ship the LGPL text and a notice, offer the complete corresponding Qt source (URL and hash of the pinned archive), keep Qt as replaceable DLLs, and include the qtbase third-party notices.
