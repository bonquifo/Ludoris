# Ludoris master implementation plan

Prepared 2026-12-21 during the planning session (Opus 5.5), for execution by the implementing session (Sonnet 5.5). The lead runs phases in order, with at most two concurrent subagents (§0 rule 9).

**Authority order.**
1. The handoff spec: `HANDOFF\CLAUDE.md` and `HANDOFF\docs\ludoris\*.md`.
2. This plan.
3. Your own judgment.

This plan makes the spec concrete. It does not relax the spec. Where the two disagree, the spec wins, unless a deviation is listed in §3 and the user has approved it.

`HANDOFF` = `C:\Ludoris\docs\handoff\`. This is a verbatim copy of the original handoff package, made on 2026-12-21 with the SHA-256 of all 38 files verified. Never edit it.

---

## 0. Operating rules for the implementing session

1. **Before each phase:**
   - At the start of every session, read `C:\Ludoris\CLAUDE.md`, this plan, and `IMPLEMENTATION_STATUS.md`.
   - Re-read the spec docs for the phase you are entering. Each phase header names them.
2. **Phase order:** strictly B0 → B1 → B2 → B3 → B4 → B5 → G1 → U1 → U2 → R1.
   - Do not create any Qt target, `.ui` file, or widget code until `IMPLEMENTATION_STATUS.md` records **G1 = PASSED**, with a link to `docs/validation/backend-gate.md`.
3. **Definition of done for every work package (WP):**
   - The code compiles in `x64-debug` and `x64-release`.
   - Its tests exist and pass under `tools\test.ps1`.
   - The CLI exercises it where applicable.
   - `IMPLEMENTATION_STATUS.md` is updated with the requirement IDs, files, the exact commands run, and the actual results (test counts, pass/fail, numbers).
   - A green build alone is never "done".
4. **No placeholders in production code:**
   - `src\` must never contain `TODO`, `FIXME`, `stub`, `mock`, `fake`, `placeholder`, `NotImplemented`, `dummy`, or any hardcoded FPS or sensor value.
   - `tools\check-placeholders.ps1` enforces this and runs inside `tools\test.ps1`.
   - Fakes live only in `tests\` and are injected through interfaces.
   - Production executables never link test-fixture code.
   - Register a CLI subcommand only once it works.
5. **Data directories:**
   - Every development and test run uses `--data-dir` pointing at `C:\Ludoris\.data\<name>` or a per-test temp directory.
   - The real `%LOCALAPPDATA%\Ludoris` store must never receive fixtures, sample games, or test sessions.
6. **Launch rules:**
   - Never launch a game.
   - `CaptureService` never launches anything except the owned PresentMon helper and, for deep analysis, the owned Ghidra helper.
   - Test scripts and tests launch only `ludoris-test-renderer.exe`.
7. **Stop and ask the user (do not work around) when:**
   - You need elevation, group membership, or a privilege. The user allows **exactly one** elevated run, which is consolidated as described in §2.
   - A real game would be inspected or captured. The user runs live-game tests personally (§2); Claude never launches or captures a real game.

   **Installing tools is pre-authorized** (§2), provided the tool adds value to the project. Record each install in `docs\dev\ENVIRONMENT.md` and `docs\THIRD_PARTY.md`.
   - You need a spec deviation that §3 does not list.
   - A destructive action is needed outside `C:\Ludoris\` or the Ludoris-owned data dirs.
   - A core gate criterion cannot be met on this machine.
8. **Commits:** the repo is git-initialized and **public on GitHub** (§2).
   - Commit at the end of each WP and push, using a descriptive message plus the attribution line from the system reminder.
   - Never commit:
     - secrets or tokens;
     - `.data\` stores or session databases;
     - build outputs or `external\vcpkg\`;
     - downloaded third-party binaries (PresentMon is fetched by `tools\bootstrap.ps1` and pinned by hash);
     - anything from the user's game library;
     - personal paths or usernames. Use `%LOCALAPPDATA%` or `<user>` placeholders in docs.
   - Before each push, run `tools\check-publish.ps1`. It is a grep for usernames, absolute user-profile paths and emails other than GitHub noreply addresses.
9. **Parallel subagents:** at most **two subagents at a time** (user limit). Use them only for independent work in different files, for example a test-renderer subagent while the lead works on storage. Never let two agents edit the same file. Each phase gate is still judged by the lead.
10. **Evidence on disk:** keep it in `docs\validation\` with one file per phase, plus `backend-gate.md`, `overhead.md`, `ui-validation.md` and `release.md`.
    - Record the machine, the tool versions and the exact commands for every result.
    - Never claim hardware validation from a fixture.
    - Label replay/fixture results as such.

---

## 1. Verified environment (probed 2026-12-21 on the target machine)

| Item | Finding | Consequence |
|---|---|---|
| OS | Windows 11 Home, build 26300, x64 | Windows Sandbox and Hyper-V are unavailable on Home. A clean-VM release test is a documented limitation. |
| CPU | AMD Ryzen 9 9950X, 16C/32T | The topology tests have a real multi-CCD part to check against. |
| RAM | 125.6 GiB | The bounded-memory tests have plenty of headroom. |
| GPUs | NVIDIA GeForce RTX 5090, 32 GiB, PCIe Gen5 x16 max, driver 621.47. **Plus an AMD Radeon iGPU** (Ryzen). | A real **hybrid multi-adapter** host. Test adapter attribution both ways. |
| NVML | `C:\Windows\System32\nvml.dll` present | NVML dynamic loading is viable. |
| Storage | 3× NVMe SSD: Crucial T710 4 TB, WD SN7100 2 TB, Samsung 990 PRO 4 TB | Real storage mapping and link-info tests are possible. |
| Display | One 2560×1440 primary | The UI reference size is 1360×790. Test DPI with `QT_SCALE_FACTOR` and Windows scaling. |
| Privileges | The user is in Administrators but **non-elevated** (UAC filtered token, `ConsentPromptBehaviorAdmin=5`). **Performance Log Users has no members.** | **PresentMon and ETW real-time capture are not possible from a normal session.** This blocks B3 real validation until the user acts (§2, item 1). |
| Visual Studio | VS 2026 Community 18.3 (MSVC **14.50.35717**) and VS 2022 17.14 (MSVC 14.44.35207) | Use VS 2026 / MSVC 14.50. |
| CMake | 4.4.2 at `C:\Program Files\CMake\bin` (VS also bundles CMake and Ninja) | Ninja generator plus a VS dev-shell import. |
| vcpkg | VS-bundled copy at `...\18\Community\VC\vcpkg`; not on PATH | Clone a pinned vcpkg into `C:\Ludoris\external\vcpkg` (see §3). |
| Windows SDK | 10.0.26100.0, with `fxc.exe`, `dxc.exe`, `mt.exe`, `signtool.exe`, `shared\d3dkmthk.h` | D3DKMT adapter-address queries and build-time HLSL compilation are available. |
| Other tools | git 2.53, Python 3.11.9, dotnet SDK 10.0.103, winget 1.30 | Python is used only for optional dev tooling, never at runtime. |
| Missing | Qt, Ninja on PATH, Java/JDK, Ghidra, PresentMon, WiX/Inno/NSIS | Qt comes via vcpkg in U1. PresentMon is fetched in B0. Ghidra and JDK need user approval. ZIP packaging needs no extra tool. |
| Disk | 926 GB free on C: | No constraint. |

---

## 2. Prerequisites and user decisions

### 2.0 Decisions recorded 2026-12-21 (authoritative; mirrored in `IMPLEMENTATION_STATUS.md`)

| # | Topic | User decision | How the plan applies it |
|---|---|---|---|
| 1, 2 | Elevation | The user will do **one** run from an elevated terminal. | All admin-only steps are consolidated into a single script, `tools\elevated-setup.ps1`. It is written at the end of B3, after B3.9 is implemented. Before running, it prints every action it will take. It does three things:<br>(a) adds the current user to **Performance Log Users**, which is needed for all normal non-elevated captures afterwards, including the user's own live-game testing;<br>(b) runs the elevated-only validation: `detailed_real` Tier K/P, plus one elevated baseline capture against the renderer;<br>(c) writes `docs\validation\elevated-run.md`.<br>The user then signs out and back in, and the non-elevated `capture_real`, `cli_e2e` and overhead suites run normally. **Until then, B3 proceeds with unit and replay tests only.** Ludoris itself never elevates or changes group membership; the user guide tells end users how to join the group. |
| 3 | Ghidra | Install any tool, JDK or SDK that adds value. | B2.8 installs **Eclipse Temurin JDK 25** (`winget install EclipseAdoptium.Temurin.25.JDK`) and **Ghidra 12.2**. Ghidra comes from the official GitHub release ZIP, verified against its published SHA-256, and extracts to `C:\Tools\ghidra_12.2_PUBLIC`. `deep_real` is then validated for real. |
| 4 | Build-time downloads | Allowed, as part of the tool permission. | vcpkg, its ports, and the PresentMon release. |
| 5 | Git | Initialize a repo and make it **public** on GitHub. | Done in the planning session (§0 rule 8). |
| 6 | Parallelism | At most **2 agents at a time**. | §0 rule 9. |
| 7 | Installer | Deferred until all features exist and the user has reviewed the product. | R1 produces the portable ZIP only. Installer work waits for the user's go-ahead. |
| — | Real games | **The user will personally test with live games from their own library.** | Claude never launches, inspects or captures a real game. U2/R1 deliver a **live-game test kit** (see R1) so the user's results come back as redacted exports Claude can analyze. |
| — | Deviations D-1…D-6 | Presented; the user raised no objection. | Treated as accepted until the user's review. Each is listed in the status file and the user guide. |

### 2.1 Original prerequisite list (kept for reference)

1. **ETW/PresentMon rights (blocks B3 real capture and the G1 gate).** Recommended: the user adds their account to **Performance Log Users** once, from an elevated terminal, then signs out and back in:
   `net localgroup "Performance Log Users" "%USERNAME%" /add`
   - Ludoris itself never does this, never prompts for UAC, and never elevates.
   - Alternative: the user runs real-capture validation commands from an elevated terminal.
   - Kernel-flag detailed tracing (Tier K/P in §3.4c: context switches, kernel disk I/O, hard faults, CPU sampling) needs full admin even with the group membership. Validating it requires the user to run one elevated test, with consent. Tier U (manifest kernel providers) is expected to work with the group alone.
2. **Ghidra deep-analysis validation (optional, S1 deep adapter).** Either the user installs **Ghidra 12.2 plus JDK 25** (for example Eclipse Temurin 25), or Ghidra 12.1.x plus JDK 21. Otherwise the adapter ships capability-gated and is validated only for "not installed", with an explicit limitation.
3. **Build-time downloads.** The following come from the internet at build time; none are needed at runtime:
   - the vcpkg repo and ports (SQLite, nlohmann-json, CLI11, GoogleTest, the CSV parser, and later Qt);
   - the pinned PresentMon release binary from GitHub.
4. **Git.** Whether to `git init` `C:\Ludoris` and commit per WP. This plan recommends yes, as a local-only repo.
5. **Parallelism.** The spec says one lead agent executes serially unless the user authorizes parallel work. Default: serial.
6. **Real-game validation (later, optional).** Ask only when needed, for example to validate DLSS Frame Generation classification. Name the specific installed title and get explicit authorization.
7. **Installer.** A portable ZIP is the default R1 deliverable. An MSI or setup.exe would require installing WiX or Inno Setup, which needs the user's approval.

---

## 3. Technology decisions, pins and spec deviations

### 3.1 Toolchain and build
- **Compiler and standard:**
  - MSVC 14.50 (VS 2026 18.3), x64, `CMAKE_CXX_STANDARD 20`, plus `/permissive- /utf-8 /Zc:__cplusplus /EHsc /W4 /guard:cf`.
  - `/WX` applies to project targets only, not third-party code.
  - Defines: `UNICODE`, `_UNICODE`, `NOMINMAX`, `WIN32_LEAN_AND_MEAN`, `_WIN32_WINNT=0x0A00`.
- **Generator:** CMake 4.4.2 with Ninja from the VS bundle. `tools\dev-env.ps1` finds VS 2026 with `vswhere -version "[18.0,19.0)"`, imports the DevShell for amd64, and sets `VCPKG_ROOT`.
- **CMakePresets.json**, using `${sourceDir}/external/vcpkg/scripts/buildsystems/vcpkg.cmake` as the toolchain:
  - `x64-debug`
  - `x64-release` (Release with `/Zi` and PDBs kept out of the package)
  - `x64-asan` (`/fsanitize=address`; the ASan runtime is present in VS)
  - `x64-release-desktop` (adds the vcpkg feature `desktop` and `-DLUDORIS_BUILD_DESKTOP=ON`; only used after G1)
  - matching build, test and package presets.
- **vcpkg:**
  - Git-clone `microsoft/vcpkg` into `C:\Ludoris\external\vcpkg` (gitignored) at a pinned commit, and record that commit as `builtin-baseline` in `vcpkg.json`.
  - Bootstrap with `-disableMetrics`.
  - Use the overlay triplet `x64-windows-v145`: dynamic linking (Qt must be dynamic for LGPL compliance) and `VCPKG_PLATFORM_TOOLSET v145`, which forces MSVC 14.50 (see §3.4).
  - `vcpkg.json` features: `tests` (gtest) and `desktop` (qtbase with widgets/gui/png, plus qtsvg).
  - The pinned versions of every port are recorded in `docs\THIRD_PARTY.md`.
- **Dependencies:**

  | Purpose | Dependency | License |
  |---|---|---|
  | Database | `sqlite3` | public domain |
  | JSON | `nlohmann-json` | MIT |
  | CLI parsing | `cli11` | BSD-3 |
  | Unit tests | `gtest` | BSD-3, tests only |
  | CSV | `vincentlaucsb` csv-parser (vcpkg port name to be confirmed in B0) | MIT |
  | UI (after G1) | `qtbase`, `qtsvg` | LGPLv3 |

  - The CSV library is required by ARCHITECTURE.md. Wrap it behind `CsvSource` so PresentMon pipe streaming and file replay share one parser.
- **No Qt Charts or Qt Graphs.** They are GPL or commercial, not LGPL. All charts are custom `QPainter` widgets.
- **Windows facilities instead of libraries:**

  | Need | Facility |
  |---|---|
  | SHA-256 | BCrypt (CNG) |
  | UUID v4 | `BCryptGenRandom` |
  | Authenticode | `WinVerifyTrust`, cache-only, no revocation network calls |
  | Counters | PDH (`PdhAddEnglishCounterW`, so counter names work in any locale) |
  | Tracing | ETW plus TDH |
  | Device properties | SetupAPI / CfgMgr32 |
  | Adapter identity | DXGI and D3DKMT |
  | Memory devices | SMBIOS through `GetSystemFirmwareTable('RSMB')` |

- **NVML:**
  - Load dynamically with `LoadLibraryExW(L"nvml.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32)`. Verify the DLL's Authenticode signer is NVIDIA before loading.
  - Fall back to `%ProgramW6432%\NVIDIA Corporation\NVSMI\nvml.dll` by full path only, with the same verification.
  - Declare only the prototypes and enums used, transcribed from NVIDIA's public API docs into `src\inventory\nvml\nvml_api.h`. Record the provenance there. Do not vendor the CUDA `nvml.h`.
  - Every symbol is optional except `nvmlInit_v2`, `nvmlShutdown` and `nvmlDeviceGetCount_v2`.

### 3.2 External collectors
- **PresentMon (frame events, required):**
  - Use the standalone console application at the pinned release in §3.4.
  - Fetch it in B0 into `third_party\presentmon\`, with `presentmon.lock.json` recording version, URL, SHA-256 and license.
  - It ships in the package as `collectors\PresentMon\`.
  - At runtime Ludoris verifies the binary's SHA-256 against the lock before running it.
- **Ghidra (optional deep analysis):**
  - Ships inside the ZIP with a JDK since 2026-12-24 (D-10). A folder the player chooses still wins over the shipped one.
  - Ludoris ships only its own GhidraScript, `tools\ghidra\LudorisExport.java`.

### 3.3 Spec deviations: proposed, need user sign-off, also recorded in the status file

| # | Deviation | Reason |
|---|---|---|
| D-1 | **Superseded by user decision 2026-12-23:** "Watch for game launches" works. It is off by default; when on, a library game is recorded as it starts. | The user asked for it to activate with the game, like the NVIDIA overlay. This replaces "Monitor only after an explicit arm/record request" for players who turn it on. No overlay is drawn. |
| D-2 | No game/launcher relationship following in v1. Only the selected executable's verified identity is matched. | The spec allows following a launcher only "if verified". There is no supported, verifiable mechanism without process-tree heuristics. Users select the actual game executable. |
| D-3 | **Superseded by D-12** (implemented 2026-12-29). Originally: **D08 (shader/pipeline compile stall)** always evaluates to `unavailable`, with the reason "no supported external provider for pipeline-creation events". | The spec requires verified provider events. A static d3d12 import or a CPU spike is explicitly not enough. |
| D-4 | Release testing on a clean VM is not possible. Smoke tests run from a freshly extracted ZIP in a new temp dir with a fresh `--data-dir`. | The host is Windows 11 Home, which has no Sandbox or Hyper-V. |
| D-5 | Window chrome: frameless, with a custom top bar that keeps Snap (via `WM_NCHITTEST` and `WM_NCCALCSIZE`). Fallback: a native frame with DWM dark caption color `#101316`. | Matches the mockup. Fall back only if snap, DPI or accessibility break, and document it if so. |
| D-6 | Frame-generation classification is reported as **unavailable** with PresentMon 2.6.1. Its frame-type tracking is avoided because of open bug #758, and it has no NVIDIA DLSS-FG frame-type value. When FG is on or unknown, app-domain metrics are labeled "may include generated presents (unclassified)", and that label is part of the comparison key. The classification code path stays implemented and tested with labeled replay fixtures, ready for a fixed PresentMon release. | The renderer cannot produce DLSS-generated frames, and the pinned collector cannot label them reliably. |
| D-7 | **User decision 2026-12-23:** an optional in-game readout (frame rate, frame time, recording time) in a corner of the game while recording. Off by default. A separate topmost, click-through, never-focused window; nothing is injected. Recordings store that it was on, and comparisons treat it as a difference in how the run was recorded. | The user asked for an overlay with minimal information. Replaces the spec's "no overlays" for players who turn it on. |
| D-9 | **User decision 2026-12-23:** while "Watch for game launches" is on, a full-screen program that is not in the library is offered to the player, who decides whether it is added. It can be turned off on its own. **Running programs** on "Add a game" lists programs that have a window, when asked. | The user asked for Ludoris to find a game's path when it launches. Widens watching from library games to the program filling the screen; nothing is added or kept without the player's choice. |
| D-10 | **User decision 2026-12-24:** Ghidra 12.2 and Eclipse Temurin JDK 25 ship in the portable ZIP, with files Ludoris does not use left out and the rest unchanged. Nothing is downloaded or installed at runtime. | The user asked for deeper analysis to work with nothing to set up. Replaces "never bundled" (§3.2, §3.4) and the spec's "if installed". |
| D-11 | **User decision 2026-12-28 (planned, `GAME_INSIGHT_PLAN.md`):** Ludoris reads a game's own settings file, read-only, from known engine locations, a small table of known games, or a file the player chooses. It stores only recognized keys and their values (cut at 64 characters), the file name and a hash, never the file. | The user asked Ludoris to learn how every game works from the outside. Widens the spec's "selected EXE or install folder" for settings files only. |
| D-12 | **User decision 2026-12-28 (planned, `GAME_INSIGHT_PLAN.md`):** D08 becomes evaluable at "Possible" confidence from the graphics driver's shader cache: folder growth during a recording (no admin) and the game's own writes to it (detailed run). Replaces D-3. | The spec asks for provider evidence; cache writes by the game's process are attributable, folder growth is weaker and labeled so. |
| D-8 | **User decision 2026-12-23 (planned, `GAME_ANALYSIS_PLAN.md`):** a trimmed copy of REA ships with Ludoris, which runs two of its file-reading commands to name a Unity or .NET game's functions. REA's agent workflow, MCP server and every tool that attaches to a program stay out. | The user asked for REA to be included. Replaces the spec's "do not integrate REA" for these two commands only. |
| D-13 | **User decision 2026-12-30 (`GAME_PAGE_PLAN.md`):** Ludoris reads launchers' local lists of installed games and Windows' installed-programs list, read-only, to name a game and its launcher. It stores only the title, the launcher id and the store id. | The user asked for the official title and launcher on each card. D-2 stays: a launcher's process is never followed to the game. |
| D-14 | **User decision 2026-12-30:** a game page replaces the drawer (screen 18) and holds screens 04, 06, 09, 10, 11, 12, 15, 16 and 17 as tabs and views inside it. Sessions lists recent recordings of all games. Screen 18's behaviour carries over: Escape and Back return focus to the same card. | The user asked for one page per game. The handoff's SCREENS.md is not edited. |
| D-15 | **User decision 2026-12-30:** a launcher's locally cached cover art may be shown on a card. It is copied into Ludoris's artwork folder like a picture the player chooses, and never committed or exported. | The user asked for cover art from the launcher. |
| D-16 | **User decision 2026-12-30:** after a game closes, Ludoris reads the engine's own log once, read-only, and keeps only recognized items. | The user asked for the most that can be learned about Unity and Unreal games. Widens D-11 from settings files to logs. |

Amended 2026-12-30 (user decisions): **D-7**, the in-game readout is off for a game in careful mode unless the player
turns it on for that game. **D-11**, Unity's settings key under `HKCU\Software\<company>\<product>` is read like a
settings file, read-only, keeping only recognized keys.

### 3.4 Pins from upstream research (checked 2026-12-21; verify locally)

The research checked primary sources: GitHub release APIs, tagged source code, and the official docs. Where a local check disagrees, the local result wins. Record the actual value in `docs\THIRD_PARTY.md` and in the status file.

| Component | Pin | License | Local verification |
|---|---|---|---|
| PresentMon console | **v2.6.1** (2026-12-04). Asset `PresentMon-2.6.1-x64.exe`, 980,320 bytes. GitHub-computed digest `sha256:809c339627136cb618b1c702a330045614d90bed42a9a4c74f0d817d8142845a`. | MIT; ship `LICENSE.txt` and `THIRD_PARTY.txt` | B0: hash matches; `Get-AuthenticodeSignature` result recorded; `--help` (prints to stderr, exits 1) saved to `docs\dev\presentmon-help-2.6.1.txt`. B3: real header and encoding. |
| vcpkg | Private clone of `microsoft/vcpkg` at the master commit of the B0 day, recorded as `builtin-baseline` | MIT | `vcpkg.json` |
| `sqlite3` | 3.55.0 | public domain (blessing) | vcpkg install log |
| `nlohmann-json` | 3.12.0 | MIT | |
| `cli11` | 2.7.2 | BSD-3-Clause | |
| `gtest` | 1.18.0 (tests only) | BSD-3-Clause | |
| `vincentlaucsb-csv-parser` | 5.3.0 (pulls in `mio` and `vincentlaucsb-classify-scalar`) | MIT, plus the dependencies' licenses | |
| Qt (U1) | **6.12.x LTS** (6.12.1 at research time), via vcpkg `qtbase` and `qtsvg` | LGPLv3 | U1 configure. Fallback: aqtinstall `msvc2022_64` 6.12.1. That build is ABI compatible with MSVC 14.50 under Microsoft's v14x rules, provided the final link uses 14.50 and nobody uses `/GL`. Qt publishes no msvc2026 package. |
| Ghidra | Ships **12.2** (D-10); a player's own **12.1.x–12.2.x** also works. 12.2 needs **JDK 25**; 12.1.x needs JDK 21. | Apache-2.0 | `deep_real` tests |

**Toolset:** vcpkg has been seen picking MSVC 14.44 instead of 14.50 when VS 2026 is installed (vcpkg issue #47302). Use the overlay triplet `triplets\x64-windows-v145.cmake`, which sets `VCPKG_PLATFORM_TOOLSET v145` and links dynamically. Verify the toolset in the vcpkg build logs.

#### 3.4a PresentMon 2.6.1 integration facts (source-verified)

- **Service:** the console app runs its own real-time ETW session. The service is **not** needed. The service is required only for the GUI, the SDK, `presentmon-cli` and hardware telemetry, so Ludoris gets GPU telemetry from NVML and PDH instead.
- **Rights:**
  - It needs Administrator **or** membership in Performance Log Users. Without them, it exits with code **6**, "session start failed". Ludoris maps that to `rights_denied`.
  - Without elevation, `SeDebugPrivilege` is missing. Some process names then show as `<unknown>`, and kernel process stop events may be missing.
  - `--process_id` still works, so Ludoris always targets by PID and **watches process exit itself**.
- **Exit codes:**

  | Code | Meaning |
  |---|---|
  | 0 | ok |
  | 1 | bad arguments (also `--help`) |
  | 6 | session start failed (rights, or the name already exists) |
  | 7 | `--terminate_existing_session` failed |

- **Argument vector** (verified against the local `--help`):
  `--process_id <PID> --output_stdout --qpc_time --no_track_input --no_console_stats --write_display_metadata --session_name Ludoris-PM-<sessionId> --timed <record_limit_s + 60> --terminate_after_timed`
  - `--write_display_metadata` adds `PresentId`, `VidPnSourceId` and `LayerIndex`. That gives a robust dedupe key.
  - `--timed … --terminate_after_timed` is a self-termination safety net in case Ludoris dies.
  - The session name is unique per session. Before starting, record it in the `operations` table so recovery can stop only **our own** orphaned sessions.
  - **Do not use:**
    - `--restart_as_admin`: it opens a visible elevated console and drops our pipes.
    - `--track_frame_type`: open bug #758 in 2.6.0/2.6.1 stops rows after a frame-generation swap chain is torn down.
    - `--exclude_dropped`, `--hotkey`, `--stop_existing_session`, `--multi_csv`.
    - `--terminate_on_proc_exit`: it needs process stop events that may be denied.
- **Expected header** for that argument vector. Parse by header **name**, never by position:
  `Application,ProcessID,SwapChainAddress,PresentRuntime,SyncInterval,PresentFlags,VidPnSourceId,LayerIndex,AllowsTearing,PresentMode,TimeInQPC,MsBetweenSimulationStart,MsBetweenPresents,MsBetweenDisplayChange,MsInPresentAPI,MsRenderPresentLatency,MsUntilDisplayed,CPUStartQPC,MsBetweenAppStart,MsCPUBusy,MsCPUWait,MsGPULatency,MsGPUTime,MsGPUBusy,MsGPUWait,MsAnimationError,AnimationTime,MsFlipDelay,PresentId`
  - The README's column table is out of date; follow the code. B3 verifies this header against a real capture. Also keep tested field maps for `--v2_metrics` and `--v1_metrics` headers, so imported or replayed CSVs from other modes work.
- **Values:**
  - Durations are in ms. `*QPC` columns are raw QPC ticks in the same domain as `QueryPerformanceCounter`.
  - `NA` marks a missing optional value (display, animation and latency fields).
  - **Missing CPU values are written as 0.** Treat 0 in the CPU and GPU busy columns as "not available" whenever `MsBetweenAppStart` is also 0 or NA. Test this.
  - **Dropped (not displayed) frame:** `MsUntilDisplayed=NA` and `MsBetweenDisplayChange=NA`.
  - **Default mode writes one row per display instance.** A present that is displayed N times yields N rows that share the same `PresentId`. The app domains therefore collapse rows by `(SwapChainAddress, PresentId)`. The `displayed` domain uses every displayed row.
- **Frame domains Ludoris defines.** Each has its own summaries and is never mixed with another.

  | Domain | Column | Notes |
  |---|---|---|
  | `app_frame` | `MsBetweenAppStart` | PresentMon 2.x "FrameTime". **The default reporting domain.** |
  | `app_present` | `MsBetweenPresents` | |
  | `displayed` | `MsBetweenDisplayChange` | Displayed rows only |

  - Per-frame CPU and GPU fields: `MsCPUBusy`, `MsCPUWait`, `MsGPUBusy`, `MsGPUWait`, `MsGPUTime` and `MsGPULatency`.
  - D01 and D02 use `MsGPUBusy / MsBetweenAppStart` on the same row.
  - Frame-generation classification is **unavailable** with 2.6.1, because frame-type tracking is disabled because of the bug. If the user's conditions say FG is on or unknown, label the app domains "may include generated presents (unclassified)". That label is part of the comparison key.
- **Streaming:**
  - With `--output_stdout`, rows are flushed per line to a **pipe** as narrow text with CRLF. A file handle on stdout would produce UTF-16 instead, so always use a pipe.
  - Rows arrive in batches about every 100 ms. They can lag by up to about 2 s while presents complete.
  - Ludoris **must drain the pipe continuously** on its own reader thread. Otherwise PresentMon's 2,048-entry buffer overflows.
  - Do not rely on the `Application` text. Identity comes from the PID.
- **Graceful stop, primary:** stop **our own** named session with `ControlTraceW(0, L"Ludoris-PM-<id>", props, EVENT_TRACE_CONTROL_STOP)`. PresentMon then drains, flushes and exits with 0. Measure the shutdown latency in B3.
- **Graceful stop, fallback:** after a timeout, `TerminateProcess` the **owned** helper, **then** stop our named ETW session, because the session survives the process being killed. Mark the stop `forced`; rows still in flight are lost.
- **Recovery:** at startup, any `Ludoris-PM-*` or `Ludoris-Detail-*` session recorded as owned in `operations` and still listed by `QueryAllTracesW` is stopped. No other session is ever touched.
- **Multiple swap chains:** group by `SwapChainAddress`. PresentMon drops a swap chain after 4 s idle. Frame-generation runtimes may present on their own swap chain.

#### 3.4b Ghidra headless facts

- `analyzeHeadless <projDir> <projName> -import <exe> -scriptPath <ludorisScripts> -postScript LudorisExport.java <out.json> <maxFnPerApi> -deleteProject -analysisTimeoutPerFile <s> -max-cpu <n> -log <tmp>\application.log -scriptlog <tmp>\script.log`
  - Always pass `-log` and `-scriptlog`; otherwise the logs go to the user directory.
  - If the analysis times out, the scripts still run. The export then marks `analysis_incomplete=true`.
- **Isolation without editing the user's Ghidra install:** run the helper with the environment variable `JAVA_TOOL_OPTIONS=-Dapplication.settingsdir=<tmp>\settings -Dapplication.cachedir=<tmp>\cache -Djava.io.tmpdir=<tmp>\jtmp`. Compiled script bundles follow the settings dir.
  - B2.8 must verify that nothing is written to `%APPDATA%\ghidra` or `%LOCALAPPDATA%\ghidra` during a run, by snapshotting those directories before and after.
  - If isolation cannot be verified, document what is written and ask the user before continuing.
- A Java GhidraScript needs no Python. Jython is off by default since 12.1, and PyGhidra would need Python.
- JDK resolution: use `JAVA_HOME`, else `PATH`, else Ghidra's `support\launch.properties`. Check the major version required by the installed Ghidra: 25 for 12.2, 21 for 12.1.

#### 3.4c ETW rights tiers for detailed tracing (B3.9)

- **Tier U: manifest providers in an ordinary real-time session.** Membership in Performance Log Users grants `TRACELOG_GUID_ENABLE`, so Tier U probably works without elevation. **Probe it per provider.** *Probed 2026-12-22 (docs/validation/B3-real-capture.md): with the group and no elevation only `Kernel-Memory` can be enabled; `Kernel-File`, `Kernel-Disk` and `Kernel-Process` fail with ERROR_ACCESS_DENIED, so file/disk I/O attribution needs Tier K (elevated).* Providers:
  - `Microsoft-Windows-Kernel-File`: file create, read and write by PID and TID.
  - `Microsoft-Windows-Kernel-Disk`: disk I/O. Decode the fields with TDH; latency availability is to be probed.
  - `Microsoft-Windows-Kernel-Memory`.
  - `Microsoft-Windows-Kernel-Process`: process and thread lifetime, which builds the TID→PID map.
- **Tier K: SystemTraceProvider kernel flags** in an `EVENT_TRACE_SYSTEM_LOGGER_MODE` session (`CSWITCH`, `DISPATCHER`, `DISK_IO`, `FILE_IO`, `MEMORY_HARD_FAULTS`). Per Microsoft docs, this effectively requires **Administrator**. Performance Log Users lacks the kernel-logger access right.
- **Tier P: `PROFILE`** sampling. This needs `SeSystemProfilePrivilege`, which only Administrators have by default.
- **Rules:**
  - Ludoris never elevates or grants rights.
  - A detailed run uses the highest tier available to its token and records which signals were collected.
  - Validating Tier K and Tier P requires the user to run `detailed_real` once from an elevated terminal, with consent.

#### 3.4d Other verified facts

- **NVML:**
  - On this DCH driver it lives at `System32\nvml.dll`; there is no NVSMI folder.
  - Prefer `nvmlDeviceGetTemperatureV` and `nvmlDeviceGetCurrentClocksEventReasons`. Fall back to the deprecated `GetTemperature` and `GetCurrentClocksThrottleReasons` only if the new symbols are absent.
  - `GetMemoryInfo_v2` can return `NO_PERMISSION`. Power is in mW.
  - Our own prototypes in `nvml_api.h` carry NVIDIA's header notice text: the Disclaimer and the U.S. Government End Users notice. `docs\THIRD_PARTY.md` cites it too.
- **D3DKMT:** include `<winternl.h>` (or `<ntstatus.h>` with `WIN32_NO_STATUS`) before `<d3dkmthk.h>`, and link `gdi32`. A cross-check route exists: `KMTQAITYPE_PHYSICALADAPTERPNPKEY` → CfgMgr `DEVPKEY_Device_BusNumber` / `DEVPKEY_Device_Address` (device number in the high word, function in the low word).
- **PDH GPU counters:**
  - Microsoft does not document them.
  - Enumerate instance names with `PdhEnumObjectItemsW` or `PdhExpandWildCardPathW`. Never build them by hand.
  - Check counter types and units with `PdhGetCounterInfoW`.
  - Probe non-admin access.
  - Note KB4490156, the "GPU Process Memory" reporting issue. Label per-process VRAM "OS-reported (WDDM)".
- **Qt LGPLv3 obligations:**
  - Ship the LGPL text and a notice that Qt is used.
  - Offer the complete corresponding Qt source: a written offer plus the exact source archive URL and hash for the pinned version.
  - Ship replaceable DLLs, which is satisfied by the ZIP layout.
  - Don't forbid reverse engineering needed for relinking.
  - Include the qtbase third-party notices.
  - Qt Charts and Qt Graphs are not used (§3.1).

---

## 4. Repository layout

```
C:\Ludoris\
  CLAUDE.md                       # instructions for agents (already written)
  IMPLEMENTATION_STATUS.md        # living status (created in B0)
  CMakeLists.txt  CMakePresets.json  vcpkg.json  vcpkg-configuration.json
  .gitignore  .editorconfig  .clang-format
  external\vcpkg\                 # pinned clone (gitignored)
  third_party\presentmon\         # pinned binary + LICENSE + presentmon.lock.json
  src\
    domain\        ids.h uuid.* units.h time.* (QpcClock, UtcPairing) result.h error.* status.h
                   measured.h dto\*.h json\*.cpp conditions.* metric_registry.*
    platform\      win_handle.h (RAII) com_ptr.h wstring.* path.* file_identity.* token.*
                   process.* (child process, argv quoting, job object) waitable_timer.* sha256.*
                   pdh_query.* etw\* setupapi.* smbios.* authenticode.*
    storage\       sqlite\(connection statement transaction) migrations\0001_initial.sql ...
                   migration_runner.* data_root.* owned_path.* repositories\*.* spool\*.* log.*
    inventory\     cpu.* memory.* storage_map.* display.* os.* dxgi_adapters.* d3dkmt.*
                   nvml\(nvml_api.h nvml_loader.* nvml_device.*) adapter_mapping.* capabilities.*
                   hardware_service.*
    inspection\    bounded_reader.* pe\(pe_reader.* pe_types.h imports.*) version_info.*
                   folder_scan.* rules\(inspection_rules.json rule_engine.*) deep\(ghidra_*.*)
                   inspection_service.*
    capture\       state_machine.* preflight.* process_watcher.* presentmon\(adapter.* field_map.*
                   csv_normalizer.*) sensors\*.* attribution.* detailed\(etw_session.* decoders.*
                   aggregator.*) spool_writer.* capture_service.* recovery.*
    analysis\      frame_metrics.* percentiles.* hitch_detector.* downsample.* sensor_stats.*
                   windows.* rules\(d01..d12).* rule_engine.* rules_config.json diagnostic_service.*
                   timeline_service.* comparison\*.* prediction\*.*
    application\   app.* (facade composing services) profile_service.* preference_service.*
                   session_service.* report_service.* maintenance_service.* events.*
                   export\(json csv html redaction).* import\*.*
    cli\           main.cpp commands\*.cpp output.* exit_codes.h
    desktop\       (U1+ only) main.cpp app_controller.* theme\* widgets\* screens\* models\* tray\*
  tests\
    unit\ storage\ static\ inventory\ capture\ metrics\ diagnostics\ prediction\ e2e\
    support\ (temp dirs, PeBuilder, fixture generators, fakes behind interfaces)
    fixtures\ (generated or self-owned only; README marks every fixture as FIXTURE)
    renderer\ (ludoris-test-renderer: src + HLSL)
    pe_fixtures\ (small self-owned programs with known imports)
  tools\ dev-env.ps1 bootstrap.ps1 build.ps1 test.ps1 e2e.ps1 overhead.ps1 package.ps1
        smoke.ps1 check-placeholders.ps1 ghidra\LudorisExport.java
  docs\ handoff\ (verbatim copy) plan\ dev\ validation\ user-guide.md LIMITATIONS.md
        THIRD_PARTY.md architecture.md cli.md data-model.md
```

Library targets are static libs:

| Target | Links | Allowed system libraries |
|---|---|---|
| `ludoris_domain` | — | none |
| `ludoris_platform` | `ludoris_domain` | Win32 only |
| `ludoris_storage` | `ludoris_platform` | — |
| `ludoris_inventory` | `ludoris_platform` | — |
| `ludoris_inspection` | `ludoris_platform` | — |
| `ludoris_capture` | `ludoris_platform` | — |
| `ludoris_analysis` | `ludoris_domain` | pure computation, no Win32 |
| `ludoris_application` | all of the above | — |

- `ludoris-cli` links only `ludoris_application`.
- A CMake check fails configure if any backend target's link closure contains `Qt6::`. This is the "UI-free" proof.
- `ludoris_analysis` stays platform-free, so it is deterministic and testable everywhere.

---

## 5. Cross-cutting contracts (implement in B0, used everywhere)

### Results and errors
- `Result<T>` is a small in-house type with value-or-`Error` semantics. MSVC's `std::expected` needs `/std:c++latest`, which is not pinned, so we avoid it.
- `Error` carries:
  - `ErrorCode code`: a stable string enum.
  - `Subsystem subsystem`
  - `std::string userMessage`: plain-language and concise.
  - `std::string technicalDetail`
  - `bool retryable`
  - optional `std::string remediation`
- The error-code catalogue lives in `src\domain\error_codes.h`, with docs in `docs\cli.md`.

### Cancellation
Long operations take a `std::stop_token`. Jobs run on `std::jthread`.

### IDs
`Id<Tag>` wraps a 128-bit UUID v4. Types: `GameId`, `BuildId`, `SnapshotId`, `InspectionId`, `EvidenceId`, `SessionId`, `StreamId`, `FindingId`, `ComparisonId`, `EstimateId`, `ArtifactId` and `OperationId`. The text form is lowercase 8-4-4-4-12.

### Measured values
- `MetricStatus` is one of `ok | unsupported | denied | not_collected | lost | invalid | ambiguous`.
- `Measured<T>` is `{ std::optional<T> value; MetricStatus status; std::string reason; SourceRef source; }`. A value is present only when `status == ok`.
- JSON always emits `"value": null` for a missing value. A missing value is never 0.

### Time
- **QPC:**
  - `QpcClock` reads the frequency once.
  - `qpc_delta_to_ns(int64 ticks, int64 freq)` converts with 128-bit-safe arithmetic (`_mul128` / `_div128`, or a split quotient/remainder) and returns an overflow error instead of wrapping.
  - All time series store `int64` elapsed nanoseconds from the session origin.
- **UTC pairing:**
  - At session start, take three `(QPC, GetSystemTimePreciseAsFileTime)` pairs and keep the one with the tightest bracket.
  - Store the pair plus the frequency in the session clock metadata.
- **UTC storage:** integer microseconds since the Unix epoch (`*_utc_us`), used only for display and record timestamps.

### Units
- `Bytes` is `int64`.
- Durations are `int64 ns`, except frame durations, which are `double` ms as PresentMon reports them.
- Rates are explicit, for example `bytes_per_s`.
- Metric definitions live in `MetricRegistry`, keyed by `metricId`. Each has a unit, scope (`system | device | process | thread`), source and description.
- Every sensor sample carries `metricId`, `entityId`, `scope`, `unit` and `status`.

### Schema versions
Every persisted or exported JSON carries `"schema": "ludoris.<kind>/<major>.<minor>"`. Algorithms carry `"algorithm": "<name>/<semver>"`. The kinds are:
- `report`, `reference`, `cli`, `conditions`
- `capture_profile`, `rules_config`, `inspection_rules`
- `spool_manifest`, `estimate`

### Process and file identity
- `FileIdentity`:
  - `{ volumeSerial: u64, fileId: 128-bit, size, lastWriteUtc }`
  - read via `GetFileInformationByHandleEx(FileIdInfo)` on a handle opened with `FILE_READ_ATTRIBUTES` and full sharing.
- `ProcessIdentity`:
  - `{ pid, creationTimeFiletime, imageFileIdentity, canonicalImagePath }`
  - A match requires a **file-identity** match. A matching basename or path string is not enough.
- **Canonical paths:**
  - `GetFinalPathNameByHandleW(FILE_NAME_NORMALIZED | VOLUME_NAME_DOS)`.
  - Long paths are kept with the `\\?\` prefix internally and shown without it.

### CLI JSON envelope
`{"schema":"ludoris.cli/1.0","command":"...","ok":true,"data":{...}}` on success, or `{"schema":"ludoris.cli/1.0","command":"...","ok":false,"error":{code,subsystem,message,detail,retryable,remediation}}` on failure. Machine output goes to stdout only. Logs and progress go to stderr.

### Exit codes

| Code | Meaning |
|---|---|
| 0 | ok |
| 1 | internal error |
| 2 | validation or usage error |
| 3 | unavailable (capability, permission or prerequisite) |
| 4 | I/O or collection error |
| 5 | canceled |

These are documented in `ludoris-cli --help` and `docs\cli.md`.

### Store ownership
- One process owns a data root at a time, through the named mutex `Local\Ludoris.Store.<sha256(dataRoot)[0..16]>`.
- A second process gets `store_busy` (exit code 3).
- Only one capture can be active per data root, enforced by the orchestrator plus the `operations` table.

### Logging
- `logs\ludoris.log` rotates at 5 MiB × 3 files.
- Full paths, usernames, serials and UUIDs are never logged. Paths are logged as a category plus a short hash.
- There is no upload code anywhere.

---

## 6. Phases and work packages

Each phase lists the spec docs to re-read, its WPs, its tests and its exit criteria. Save evidence to `docs\validation\B<n>.md`.

### B0: environment, build system, domain
*Re-read: handoff CLAUDE.md, ARCHITECTURE.md, TESTING.md and IMPLEMENTATION_PLAN.md.*

- **B0.1 Bootstrap the repo.**
  - Already done in the planning session:
    - `git init`;
    - the public GitHub remote;
    - `.gitignore` and `.gitattributes`;
    - the handoff copied to `docs\handoff\` (hash-verified);
    - a minimal `README.md`;
    - a skeleton `IMPLEMENTATION_STATUS.md` containing the decisions.
  - Still to do here:
    - add `.editorconfig`, `.clang-format` and `tools\check-publish.ps1`;
    - extend `.gitignore` as the build is introduced;
    - extend `IMPLEMENTATION_STATUS.md` so it has these sections:
    - Decisions
    - Phase table
    - Requirement matrix: S1, H1, C1, C2, A1, A2, P1, DB1, T1, UI-01…UI-20, R1
    - Commands
    - Test results
    - Supported and unsupported capabilities
    - Known limitations
- **B0.2 Write the dev scripts.** All are PowerShell 5.1-compatible, take a `-DataDir` argument where relevant, and propagate exit codes with `$LASTEXITCODE`.
  - `tools\dev-env.ps1`
  - `tools\bootstrap.ps1`: clones and bootstraps vcpkg at the pin, fetches PresentMon and verifies its SHA-256.
  - `tools\build.ps1 -Preset <p>`
  - `tools\test.ps1 -Preset <p> -Suite fast|real|all`: writes JUnit XML plus a Markdown summary to `out\test-reports\<utc>\`.
  - `tools\check-placeholders.ps1`
- **B0.3 Set up CMake and vcpkg** as described in §3.1 and §4. Add `ludoris_add_test()` helpers that attach CTest labels.
- **B0.4 Build the domain library:**
  - everything in §5;
  - DTOs for every ARCHITECTURE.md domain object, with JSON round-trip;
  - `TestConditions` validation with these fields:
    - route/scenario ID and notes;
    - width and height;
    - preset; render scale;
    - AA/upscaler (`native | dlss_* | fsr_* | xess_* | other | unknown`);
    - frame generation (`off | on | unknown`) and RT (`off | on | path_tracing | unknown`);
    - fps cap (`null` = uncapped, or a value); vsync (`on | off | unknown`); display refresh;
    - warmup seconds and segment;
    - `source` (`manual | detected | unknown`) **per field**.
- **B0.5 Build the CLI skeleton:**
  - CLI11 app with the global options `--data-dir`, `--json` (the default for machine output), `--verbose` and `--log-file`;
  - commands `--version` and `doctor --json` (environment, toolchain build info, and capability probes added as they are implemented);
  - a console Ctrl+C handler wired to a `stop_source`.
- **B0.6 Set up the test harness:** GoogleTest with `gtest_discover_tests` and labels. Initial unit tests cover:
  - uuid format and uniqueness;
  - QPC conversion, including near-overflow, negative and zero-frequency cases;
  - `Result` semantics;
  - JSON round-trip for every DTO;
  - conditions validation.
- **B0.7 Record dependencies and the environment:**
  - `docs\THIRD_PARTY.md`: name, version, license, URL, how it is obtained, and whether it is shipped.
  - `docs\dev\ENVIRONMENT.md`: the §1 table plus exact versions.
- **B0.8 Verify PresentMon locally:**
  - Download v2.6.1 and verify its SHA-256 against §3.4.
  - Record the result of `Get-AuthenticodeSignature`.
  - Run `--help` (it prints to stderr and exits with code 1) and save the output to `docs\dev\presentmon-help-2.6.1.txt`.
  - Confirm that every flag in §3.4a exists.
  - Record whether ETW rights exist; capture itself is tested in B3.

**Exit B0:**
- A clean configure, build and `ctest` pass for `x64-debug` and `x64-release`, without Qt.
- `check-placeholders` passes.
- `ludoris-cli --version` and `ludoris-cli doctor --json` run.
- The status file and manifests exist.

### B1: local state and inventory (DB1, H1)
*Re-read: DATABASE.md, RUNTIME_PROFILING.md §H1 and ARCHITECTURE.md.*

- **B1.1 SQLite layer:**
  - RAII `Connection`, `Statement` and `Transaction`, with a prepared-statement cache.
  - Error mapping, including `SQLITE_FULL` → `disk_full`.
  - On open: `PRAGMA foreign_keys=ON`, `journal_mode=WAL`, `synchronous=FULL`, `busy_timeout=5000`.
- **B1.2 Migrations:**
  - Write `0001_initial.sql`, implementing **every** DATABASE.md table, including `finding_evidence`, `estimate_sources`, `import_provenance`, `operations`, `artifacts` and `preferences`.
  - Column and constraint decisions:
    - **Identifiers:** UUIDs are `TEXT PRIMARY KEY`. Hot tables (frames, sensors) also get an integer surrogate `sid` on `sessions` and reference it.
    - **Time and size columns:** timestamps are `INTEGER` µs UTC; elapsed times are `INTEGER` ns; byte counts are `INTEGER`.
    - **JSON columns:** `TEXT` with `CHECK(json_valid(col))`.
    - **Enums:** `TEXT` with `CHECK(col IN (...))`.
    - **Delete rules:** `RESTRICT` by default. Session detail tables (`session_streams`, `frame_intervals`, `sensor_samples`, `events`, `summaries`, `findings`, `finding_evidence`) use `ON DELETE CASCADE` from `sessions`.
    - **`frame_intervals`:** `WITHOUT ROWID`, primary key `(session_sid, stream_sid, seq)`, plus an index on `(stream_sid, elapsed_ns)`.
    - **`sensor_samples`:** primary key `(session_sid, channel_id, seq)`, plus an index on `(session_sid, channel_id, start_ns)`.
    - **`summaries`:** a unique key on `(session_id, stream_id, domain, selector, algorithm_version)`.
    - **`games.availability_status`:** one of `available | missing | path_not_saved | archived`.
    - **`sessions.origin`:** `local | imported`.
    - **`sessions.kind`:** `baseline | detailed`.
    - **`sessions.state`:** covers every C1 state, including terminal ones.
    - **Estimates:** they live only in `estimates`, never in `sessions`; this is enforced by schema separation.
  - Runner behavior:
    - Store a SHA-256 checksum per migration.
    - Apply each migration in its own transaction.
    - Roll back on failure.
    - Refuse a DB whose schema is newer than the app knows, with error `schema_newer_than_app`.
    - `checkIntegrity()` runs `PRAGMA integrity_check`, `foreign_key_check` and artifact verification.
- **B1.3 Data root and owned paths:**
  - `DataRoot` resolves to `%LOCALAPPDATA%\Ludoris` or `--data-dir`, with subdirectories `db\ sessions\{staging,committed} artwork\ cache\ logs\ tmp\`.
  - `OwnedPath` canonicalizes a path, requires it to be under the root, and rejects any component that has `FILE_ATTRIBUTE_REPARSE_POINT`.
  - Every delete goes through `OwnedPath`. Also add the store mutex and logging (§5).
- **B1.4 Repositories:** one per aggregate, with keyset pagination for lists and immutable inserts for `hardware_snapshots`. There is no update path for snapshots.
- **B1.5 ProfileService** (CLI: `games add|list|info|rename|relocate|remove|set-art|validate`):
  - `add(path, title, consent)`
    - **Executable path:**
      - Check the PE signature by reading 4 KiB.
      - Record the file identity.
      - Store `selected_path` only if `consent=true`. Otherwise store only `path_identity` (a hash) and set availability to `path_not_saved`.
    - **Folder path:**
      - Enumerate candidate `.exe` files with a depth of at most 3 and at most 2,000 entries.
      - Skip reparse points.
      - Return a candidate list, and flag known launcher, crash-reporter and anti-cheat helper names as `likely_not_game`.
      - Never auto-pick when there is more than one candidate. The CLI requires `--exe`.
  - `list(query, sort ∈ {recent_activity, name, avg_fps, one_pct_low, last_capture}, filter ∈ {all, with_reports, inspected, added_only, missing}, page)`
  - `get`, `rename`
  - `setArtwork`: copies a user-chosen PNG/JPEG of at most 10 MiB into `artwork\<gameId>.<ext>`, after validating the image header.
  - `relocate(newPath)`: identity check; if the file changed, flag `build_changed`.
  - `remove(id, retention ∈ {keep_reports, delete_all})`
    - `keep_reports` sets availability to `archived` and clears the path.
    - `delete_all` deletes the sessions and their artifacts in one transaction, then the profile.
    - Game files are never touched.
  - `validateSelectedFile` returns `available`, `missing` or `changed`.
- **B1.6 PreferenceService** (CLI: `prefs list|get|set`):
  - Typed keys with JSON validation, each with a range.
  - Defaults:

    | Group | Key | Default | Allowed range |
    |---|---|---|---|
    | layout | `layout.view` | `grid` | — |
    | layout | `layout.sort` | `recent_activity` | — |
    | layout | `layout.filter` | `all` | — |
    | layout | `layout.search` | `""` | — |
    | capture | `capture.sample_interval_ms` | 1000 | 250–5000 |
    | capture | `capture.record_limit_s` | 1800 | 60–7200 |
    | capture | `capture.arm_timeout_s` | 600 | 60–3600 |
    | capture | `capture.spool_max_bytes` | 256 MiB | 32 MiB–4 GiB |
    | capture | `capture.detailed_limit_s` | 120 | 30–600 |
    | capture | `capture.retain_raw` | false | — |
    | privacy | `privacy.save_summaries` | true | — |
    | privacy | `privacy.include_paths_in_exports` | false | — |
    | background | `background.start_with_windows` | false | — |
    | background | `background.minimize_during_capture` | true | — |
    | background | `background.pause_analysis_during_play` | true | — |
    | background | `background.run_after_close` | false | — |
    | hardware | `hardware.selected_adapter` | none | — |
    | deep | `deep.ghidra_path` | none | — |

- **B1.7 Inventory providers and HardwareService (H1).** CLI: `hardware snapshot|adapters|choose|capabilities|explain`.
  - **CPU:**
    - `GetLogicalProcessorInformationEx(RelationAll)`: packages, cores, logical processors across **all groups**, L1/L2/L3 sizes and sharing, efficiency classes.
    - `__cpuid` gives the brand string, vendor, family, model and stepping.
    - A versioned microarchitecture lookup (`cpu_arch_table v1`) returns `Unknown` when there is no entry.
    - The registry `~MHz` value is labeled "reported nominal".
  - **Memory:**
    - `GlobalMemoryStatusEx`, `GetPhysicallyInstalledSystemMemory` and `GetPerformanceInfo` (commit total/limit, page size).
    - SMBIOS type 16/17 parser with full bounds checks: size, speed, configured speed, type, form factor, locator, manufacturer and part number. **Never the serial number.**
    - Channel mode is reported as `Unknown (not verifiable)`. It is never inferred from the number of modules.
  - **Storage:**
    - Map a path through `GetVolumePathNameW` → `GetVolumeNameForVolumeMountPointW` → `IOCTL_VOLUME_GET_VOLUME_DISK_EXTENTS`. More than one extent is reported as `ambiguous` (spanned, RAID or Storage Spaces).
    - Then query `\\.\PhysicalDriveN` (opened with access 0) using `IOCTL_STORAGE_QUERY_PROPERTY`: device and adapter properties, seek penalty and trim.
    - Get size from `IOCTL_DISK_GET_DRIVE_GEOMETRY_EX`, with a status if access is denied.
    - Walk CfgMgr32 from the disk devnode to its parent PCI controller, then read `DEVPKEY_PciDevice_CurrentLinkSpeed/Width` and `MaxLinkSpeed/Width`. Report negotiated and maximum separately.
    - Free and total bytes come from `GetDiskFreeSpaceExW`.
  - **Display:** `QueryDisplayConfig` gives the mode and the refresh rate as a rational. The DXGI output (`IDXGIOutput6::GetDesc1`) gives the HDR color space and the owning adapter LUID.
  - **OS:** `RtlGetVersion` plus the UBR from the registry, and the HAGS state (recorded as a confounder).
  - **GPUs (DXGI):**
    - `IDXGIFactory6` enumeration; exclude software adapters by flag and by the Microsoft Basic Render Driver ID.
    - Per adapter: name, vendor, device, subsys, rev, dedicated memory, LUID, and the UMD driver version via `CheckInterfaceSupport`.
    - `D3DKMTOpenAdapterFromLuid` plus `D3DKMTQueryAdapterInfo(KMTQAITYPE_ADAPTERADDRESS)` gives the PCI bus, device and function.
  - **NVML:**
    - Loaded as described in §3.1.
    - Per device: name, UUID (internal only, redacted on export), PCI info, total memory, max and current PCIe generation and width, max clocks, power limit, and the driver and NVML versions.
    - Unsupported returns map to `unsupported`, `denied` or `lost`.
  - **Adapter mapping:**
    - The mapping quality is one of:
      - `exact_pci` (DXGI PCI address equals NVML `busId`);
      - `vendor_device_unique`;
      - `ambiguous`;
      - `nvml_unavailable`.
    - Every NVIDIA adapter is listed, not just index 0.
    - `chooseAdapter` persists the choice by LUID plus NVML PCI busId. The LUID changes on reboot, so re-resolve it by PCI address.
  - **Capability probe:** a `CapabilityRegistry` of `{id, status, reason, remediation, probedAtUtc}`. The capability IDs are:

    | Group | Capability IDs |
    |---|---|
    | Adapter | `adapter.nvidia_present` |
    | NVML | `nvml.loaded`, `nvml.utilization`, `nvml.memory`, `nvml.clocks`, `nvml.temperature`, `nvml.power`, `nvml.clock_event_reasons`, `nvml.pcie_link`, `nvml.pcie_throughput`, `nvml.process_memory` |
    | PDH | `pdh.gpu_engine`, `pdh.gpu_process_memory`, `pdh.physical_disk` |
    | Hardware info | `smbios.memory_devices`, `storage.link_info` |
    | ETW and frames | `etw.realtime_rights` (token in Performance Log Users S-1-5-32-559 or elevated, via `CheckTokenMembership`), `frames.presentmon` (binary present, hash matches, flags verified, rights), `etw.detailed_kernel`, `etw.cpu_sampling` (`SeSystemProfilePrivilege` present in the token) |
    | Deep analysis | `deep.ghidra` |

    - `explainUnavailable(id)` returns the user text and remediation.
    - Probes are cheap and never run in a loop.
  - **`snapshot()`:** stores an immutable `hardware_snapshots` row with the source and freshness of every field. It is taken on request, on arm, and never on a timer.
- **B1.8 Artifacts and interchange base:**
  - The artifact registry records the owned relpath, kind, size, SHA-256 and retention.
  - Redaction engine. It strips:
    - absolute paths, which become a category plus the file name, or are dropped;
    - GPU UUIDs, disk and memory serials;
    - user and computer names.

    It keeps model IDs and opaque session IDs.
  - CSV writer: RFC 4180 quoting, plus a **formula-injection guard** that prefixes `'` to any cell starting with `= + - @ \t \r`.
  - HTML text and attribute escaper.
  - Import guard framework: size cap of 64 MiB, a schema-version allowlist, and strict field validation.
- **B1.9 MaintenanceService** (CLI: `maintenance usage|purge|check|recover`):
  - `usage` gives bytes per category.
  - `purge(scope, confirm)` reports deletion counts. It is refused while a capture is active and only touches owned paths.
  - `recoverOrphans`, `checkIntegrity`.
- **Tests:**
  - **storage label:**
    - a fresh DB; reopening it;
    - migrating a v1 fixture DB (built in the test by applying only 0001 and inserting data) to the latest schema;
    - rollback from an injected failing migration;
    - refusing a newer schema; foreign-key integrity;
    - Unicode titles and paths (CJK, emoji, spaces);
    - paths longer than 260 characters;
    - 64-bit values (QPC ticks and byte counts above 4 GiB);
    - a read-only DB file;
    - disk full, simulated with `PRAGMA max_page_count`;
    - add, relocate and remove leaving a fixture "game" folder byte-identical (hash and timestamps);
    - archive retention; layout persistence round-trip;
    - purge staying inside the owned root;
    - a reparse-point escape attempt (create a junction in the test temp dir; this needs no admin) being rejected.
  - **inventory (unit):** SMBIOS parser fixtures, including truncated and overlapping structures; PCI mapping cases (exact, ambiguous, missing NVML) through fake provider interfaces.
  - **inventory_real** (runs on the host):
    - an NVIDIA adapter is found;
    - the RTX 5090 maps by `exact_pci`;
    - the AMD iGPU is listed as non-NVIDIA;
    - the logical processor count equals `GetActiveProcessorCount(ALL_PROCESSOR_GROUPS)`;
    - total RAM matches `GlobalMemoryStatusEx`;
    - when `nvidia-smi` is present, name, driver, VRAM and PCIe max are cross-checked against `nvidia-smi --query-gpu`, as an independent tool;
    - the storage mapping of `C:\Ludoris` resolves to a physical NVMe device with link info or an explicit status.

**Exit B1:** the storage and inventory tests pass; `hardware snapshot --json` on the host shows real values and explicit statuses; the profile safety tests pass.

### B2: static inspection engine (S1)
*Re-read: STATIC_ANALYSIS.md.*

- **B2.1 `BoundedFileReader`:**
  - Reads at explicit offsets with `ReadFile`, using `OVERLAPPED` offsets.
  - Opens files `GENERIC_READ` with full sharing.
  - Caps each read at 16 MiB.
  - Provides checked-arithmetic helpers: `checked_add` and `checked_mul`, returning `Result`.
- **B2.2 PE parser** (own bounded implementation; never maps the image, never calls `LoadLibrary`):
  - Headers: DOS header, `e_lfanew` bounds (at most 64 MiB, inside the file), `PE\0\0` signature, COFF header (machine, at most 96 sections, timestamp, characteristics).
  - Optional header magic `0x10b` (PE32) or `0x20b` (PE32+), with a `SizeOfOptionalHeader` consistency check, plus subsystem, `DllCharacteristics` and `SizeOfImage`.
  - Data directories: at most 16.
  - Section table, and RVA→file offset mapping that handles a `VirtualSize` larger than `SizeOfRawData`.
  - **Imports:** at most 4,096 descriptors and at most 65,536 thunks in total; names up to 512 characters; the ordinal flag for both PE32 and PE32+; cycle and overlap guards.
  - **Delay imports:** `ImgDelayDescr` with `rvaBased`.
  - **Recorded presence only:** export count, the debug directory (never its PDB path text), TLS, CLR header (managed), the security directory, and overlay size.
  - **Protector or packer markers:** section names `UPX*`, `.vmp*`, `.themida`, `.winlice`, `.enigma*` and similar, recorded as weak evidence. When present, deep analysis is disabled for the build.
- **B2.3 Version info and signing:**
  - Version strings via `GetFileVersionInfoSizeExW` / `GetFileVersionInfoExW(FILE_VER_GET_NEUTRAL)` and `VerQueryValueW`: `FileVersion`, `ProductVersion`, `OriginalFilename`, `ProductName`, `CompanyName`. The spec sanctions these Win32 version resource functions; they read data only.
  - Authenticode via `WinVerifyTrust` with `WTD_REVOKE_NONE`, `WTD_CACHE_ONLY_URL_RETRIEVAL` and no UI. Status is one of:
    - `signed_valid`
    - `unsigned`
    - `invalid`
    - `untrusted_root`
    - `unknown`

    plus the publisher CN.
- **B2.4 SHA-256:** a streaming BCrypt implementation with 1 MiB buffers, `stop_token` checks per buffer and progress callbacks. It hashes the chosen executable only.
- **B2.5 Folder scan:**
  - Covers only the selected install folder.
  - Limits: depth at most 4, at most 50,000 entries, a 30 s budget, cancellable.
  - It does not follow reparse points or leave the volume, and it never opens archives.
  - It produces counts by category, never file contents:
    - archives (`.pak .utoc .ucas .bundle .assets .resS .rpf .archive .vpk .wad .bnk .pck` …);
    - known runtime libraries;
    - folder markers (`*_Data\`, `Engine\Binaries\`, `Content\Paks\` …).
- **B2.6 Rule engine:**
  - Rules live in `inspection_rules.json` (`ludoris.inspection_rules/1.0`), embedded as a resource. Each rule has:
    - `ruleId`, version and match type (`import_dll | import_fn | delay_import_dll | file_present | folder_present | pe_field`);
    - subsystem (`graphics_api | engine | memory_api | file_io_api | sync_api | thread_api | upscaler | frame_generation | low_latency | audio | anti_cheat | protection | runtime`);
    - strength (`strong | weak`);
    - a permitted-conclusion template, taken from the STATIC_ANALYSIS.md table.
  - Each evidence row records:
    - the module name;
    - a file relpath relative to the install root (redacted on export);
    - the PE field and file offset or RVA;
    - the observed value and status;
    - the rule ID and version;
    - the explanation.
  - Ambiguous engine hints produce a **candidate list**.
  - When there is no evidence, the result is explicitly `Unknown`.
  - No rule may ever output CPU, GPU or RAM "bound". A unit test asserts that no static rule's output schema can carry a bottleneck class.
- **B2.7 InspectionService:**
  - `inspect(gameId, {hash=true, folderScan=true, deep=false}, stop_token)`.
  - Creates a `GameBuild` when the identity or hash is new. When it changed, the previous inspection becomes `historical`.
  - Inspection status is one of `running | completed | partial | failed | canceled | deferred`.
  - While a capture is active and `pause_analysis_during_play` is on, the job becomes `deferred`. The CLI returns exit code 3 with the reason.
  - `latest(gameId)` returns the latest inspection.
  - `evidence(inspectionId, filter)` returns its evidence.
  - Static facts are compared with runtime facts only through a matching `build_id`.
- **B2.8 Deep Ghidra adapter** (capability `deep.ghidra`):
  - **Setup (pre-authorized, §2.0 row 3):**
    - Install Temurin JDK 25 with winget.
    - Download Ghidra 12.2 from the official GitHub release, verify its published SHA-256, and extract it to `C:\Tools\ghidra_12.2_PUBLIC`.
    - Record both in `docs\dev\ENVIRONMENT.md`.
    - The product never installs either; this is a developer-machine setup for validation.
  - Discovery:
    - Find `support\analyzeHeadless.bat` and `Ghidra\application.properties`.
    - Check the version is in the supported range.
    - Resolve the JDK through Ghidra's launch properties or `JAVA_HOME`.
  - Refusals:
    - It refuses while a capture is active.
    - It refuses for builds with protection markers.
    - It requires explicit user confirmation per build (CLI: `--deep --confirm-authorized`).
  - Run:
    - Use a private temp project under `tmp\ghidra-<id>\`, with `-deleteProject`, `-analysisTimeoutPerFile` and `-max-cpu`. Always pass `-log` and `-scriptlog`.
    - Run inside a Job Object with kill-on-close and a timeout (default 15 min), cancellable.
    - Redirect Ghidra's user settings and cache to the temp dir with `JAVA_TOOL_OPTIONS`, as described in §3.4b.
    - Verify that `%APPDATA%\ghidra` and `%LOCALAPPDATA%\ghidra` are untouched.
    - Check that the JDK's major version matches what the installed Ghidra requires.
    - Do no network lookups and no symbol acquisition.
  - `LudorisExport.java` emits bounded JSON:
    - the sections;
    - for each watched external API (allocator, graphics, file I/O, thread/sync), up to N referencing functions with entry RVA, name (non-default names only) and xref count;
    - the analysis completeness flags.

    It never emits decompiled text.
  - The result is validated against the schema and stored as evidence with `source=ghidra` and the exe hash.
  - Missing, unsupported or failed runs leave basic inspection intact and record the reason.
- **B2.9 CLI:** `inspect --game <id> [--deep --confirm-authorized] [--no-hash] [--no-folder-scan]`, `games evidence <id> [--subsystem]`. Ctrl+C cancels and produces a `partial` result.
- **Tests (static label):**
  - **`PeBuilder` (test support)** generates synthetic PE32 and PE32+ images:
    - well-formed images;
    - delay imports, ordinal imports, zero imports;
    - truncation at every header boundary;
    - `e_lfanew` past EOF or huge;
    - `NumberOfSections` of 0, 97 or 65,535;
    - an `SizeOfOptionalHeader` mismatch;
    - an import RVA outside all sections;
    - unterminated and over-long names;
    - descriptor cycles and overlapping sections;
    - a declared size above 2 GiB.
  - **Compiled self-owned fixtures** in `tests\pe_fixtures\`:
    - `pe_fx_gfx.exe` imports d3d12, dxgi, HeapAlloc, VirtualAlloc, ReadFile, CreateFile2, AcquireSRWLockExclusive and WaitForSingleObject.
    - `pe_fx_delay.exe` uses `/DELAYLOAD:d3d11.dll` and `/DELAYLOAD:dxgi.dll`.
    - Both are cross-checked against `dumpbin /imports` output, parsed at test time, as an independent tool.
  - Access denied: a temp file with a deny ACE for the current user.
  - An absent file; a long path; Unicode and spaces in paths.
  - A changed hash creates a new build and marks the old inspection historical.
  - A multi-candidate folder returns candidates and does not auto-pick.
  - Cancellation mid-hash, using a 2 GiB sparse temp file.
  - **Non-mutation:** SHA-256, `LastWriteTime` and `CreationTime` are unchanged before and after. `LastAccessTime` is documented as outside our control.
  - Every evidence row has a source, location and rule version.
  - The CLI JSON contains explicit missing states.
  - **deep:**
    - Unit tests for discovery (fake install-tree fixture, labeled) and for export-JSON validation.
    - A `deep_real` test runs against `pe_fx_gfx.exe`, with and without a PDB beside it, only if Ghidra is installed. Otherwise it records "not validated: Ghidra not installed" in the gate document.

**Exit B2:** the static tests pass; real CLI inspection of the fixtures and of `ludoris-test-renderer.exe` shows real observations; the deep adapter is validated or has an explicit capability reason.

### B3: collection (C1, C2)
*Re-read: RUNTIME_PROFILING.md (all of it), ARCHITECTURE.md §Concurrency and DATABASE.md §Lifecycle.*

**Precondition:** real-capture tests require ETW rights, which the single elevated run provides (§2.0, rows 1 and 2).
1. Implement B3.0–B3.10 with unit and replay tests, plus `capture_real` and `detailed_real` tests that skip cleanly when rights are missing.
2. Write `tools\elevated-setup.ps1`.
3. **Stop and ask the user to run it once from an elevated terminal, then sign out and back in.**
4. Run the non-elevated real suites and finish B3.

The non-rights parts of B4 can proceed while waiting for the user.

- **B3.0 Test renderer:** see §7. It is built here, before capture, because the capture tests need it.
- **B3.1 Clock:** the session origin QPC, UTC pairing, monotonic validation, segment splitting on QPC regression, process change or provider restart, and gap and loss markers.
- **B3.2 ProcessWatcher (arming):**
  - **Discovery loop:**
    - It runs only while Armed, bounded by the arm timeout.
    - Every 500 ms it calls `EnumProcesses` and filters by image basename (case-insensitive), using `QueryFullProcessImageNameW` on a `PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE` handle.
    - It opens the image file and compares its **FILE_ID_INFO** with the profile identity, and reads the creation time with `GetProcessTimes`.
  - **Match outcomes:**
    - Exactly one verified match binds `pid` plus creation time.
    - More than one emits an `ambiguous_process` event, and the CLI requires `--attach-pid`.
    - A same-name process at a different path is rejected with an event.
  - **Explicit attach:** `--attach-pid` attaches to a running process, with the same identity check.
  - **Handle and access rules:**
    - The handle stays open for the whole session, so PID reuse cannot redirect the capture. Creation time is re-verified.
    - It requests only minimal access rights.
    - On access denied it records `denied` and does not retry.
- **B3.3 Owned child processes:**
  - Quote argv with rules compatible with `CommandLineToArgvW`, round-trip tested.
  - Call `CreateProcessW` with a full `lpApplicationName`, `STARTUPINFOEXW` and `PROC_THREAD_ATTRIBUTE_HANDLE_LIST` limited to the pipe handles.
  - Creation flags: `CREATE_NO_WINDOW | CREATE_SUSPENDED | CREATE_NEW_PROCESS_GROUP | CREATE_UNICODE_ENVIRONMENT`.
  - Assign the process to a Job Object (`KILL_ON_JOB_CLOSE | DIE_ON_UNHANDLED_EXCEPTION`), then resume it.
  - Capture stdout through a pipe, and stderr into a ring buffer of at most 64 KiB.
  - The game is never put in the job.
- **B3.4 PresentMon adapter:**
  - Verify the binary hash. The capability probe checks rights and the verified flag set.
  - Build the argument vector from §3.4a, which is verified against the local `--help`.
  - Record the session name in `operations` before starting PresentMon. Map exit code 6 to `rights_denied` or `session_conflict`, using the stderr text.
  - **Streaming:**
    - The stdout pipe is narrow text with CRLF. A dedicated reader thread drains it continuously into `CsvSource`, then `FieldMap`.
    - The field map is detected from the CSV header: default (2.6.1), `--v2_metrics` or `--v1_metrics`.
    - An unknown or missing required column fails with `schema_mismatch`, naming the columns.
    - Handle `NA`. Treat the CPU/GPU zero-as-missing rule in §3.4a as a status, not as a value.
  - **Normalization to `FrameSample`:**
    - process identity, swapchain and present runtime;
    - provider sequence and frame type;
    - QPC → elapsed ns;
    - each metric kind plus duration;
    - display outcome;
    - optional CPU and GPU durations.
  - **Frame domains** (exact semantics per §3.4a):
    - `app_frame`, `app_present` and `displayed`.
    - Frame-generation classification is `unavailable` with 2.6.1. It is recorded as session metadata and becomes part of the comparison key.
  - **Dedupe and selection:**
    - Collapse the repeated display-instance rows into one app-domain frame per `(SwapChainAddress, PresentId)`. The displayed domain keeps every displayed row.
    - Exact duplicate rows (same `PresentId` and same display QPC) are dropped and counted. Equal durations are legitimate and are never deduplicated.
    - Maintain a stream registry and select the render stream by sustained presents. If the top two streams are within 20%, the stream is ambiguous, and `--stream` selects it manually.
    - Never sum streams.
  - **Shutdown** (§3.4a):
    - Primary: `ControlTraceW(EVENT_TRACE_CONTROL_STOP)` on our own session name. PresentMon then drains and exits 0. Wait for it, with a timeout of 10 s that is measured and tuned.
    - Fallback: terminate the **owned** helper, stop our named session, and mark the stop `forced`.
    - Because of the roughly 2 s row lag, stop the ETW session only after the target exits or the user stops, then keep reading until EOF.
  - **Replay path:** the same parser runs over labeled CSV fixtures.
- **B3.5 Sensors.** A 1 Hz sampler thread on a high-resolution waitable timer; no busy loops. Each sample has a `[start_ns, end_ns]` interval and a status.

  | Signal | Source | Notes |
  |---|---|---|
  | Process CPU | `GetProcessTimes` deltas | Reported both as core-equivalents and as % of logical capacity. |
  | System CPU | `GetSystemTimes` deltas | |
  | Process memory | `GetProcessMemoryInfo` (`PROCESS_MEMORY_COUNTERS_EX2` if available, else `_EX`) | Working set, private commit, page-fault counter delta. |
  | System memory | `GlobalMemoryStatusEx`, `GetPerformanceInfo` | Available bytes, commit total/limit. |
  | Process I/O | `GetProcessIoCounters` deltas | Labeled "process I/O, not physical disk". |
  | Storage | PDH `PhysicalDisk(<n> *)` for the mapped disk | Read bytes/s, `Avg. Disk sec/Read`, `Current Disk Queue Length`. If the mapping is ambiguous, status is `ambiguous`. |
  | GPU device | NVML on the selected device | Utilization, memory used/total, temperature, graphics/memory/SM clocks, power, clock-event reasons, current PCIe generation/width, PCIe throughput where supported. |
  | GPU per process | PDH `GPU Engine(pid_<pid>_*)` utilization per engine type and LUID; PDH `GPU Process Memory(pid_<pid>_*)` dedicated/shared | Wildcards are expanded once after binding and re-expanded every 10 s. Device aggregate (`GPU Adapter Memory`) is labeled separately. |

  - Ludoris never calls `QueryVideoMemoryInfo` and labels the result a game budget.
- **B3.6 Adapter attribution:**
  - From the PDH GPU Engine data, find the LUIDs with nonzero 3D or compute time for the bound PID.
  - Exactly one LUID that maps to the selected NVIDIA adapter gives `verified`.
  - An NVIDIA LUID other than the selected one gives a `mismatch`: board-level readings are labeled "selected GPU only", and the user is told which adapter rendered.
  - Activity only on a non-NVIDIA adapter gives `not_nvidia`. Frames are kept and NVML readings are labeled not attributable.
  - None or several give `ambiguous`.
  - The attribution evidence is stored per session.
- **B3.7 Spool and lifecycle:**
  - The staging dir is `sessions\staging\<sessionId>\`.
  - **Spool files:**
    - `frames.spool` and `sensors.spool`: an append-only binary format with a header (magic, schema version, stream table) and 64 KiB blocks, each with a CRC32.
    - `manifest.json`: state, counters, limits and the provider stderr tail.
    - The optional raw PresentMon CSV is kept only if `retain_raw` is on.
  - **Queues:**
    - Bounded single-producer/single-consumer queues: 65,536 frames and 4,096 sensor samples.
    - Overflow increments `queue_overflow` counters and is never silent.
  - **Writer thread:** flushes every 1 s and counts bytes against `spool_max_bytes`. Reaching the cap means stop with reason `storage_limit` and `incomplete=true`.
  - **Finalization:**
    - Validate the spool, then insert streams, frames, sensors and clock metadata into the DB in **one transaction**.
    - Mark the manifest `committed`, then delete the staging dir. The raw file is deleted unless it is retained.
  - **Recovery at startup:**

    | DB row | Staging dir | Action |
    |---|---|---|
    | Pending or active | Present | `interrupted`; offer `sessions recover <id>` to finalize as partial. Never mark it completed. |
    | Committed | Present | Delete staging. |
    | None | Present | Orphan: delete (owned path only). |

- **B3.8 CaptureService and state machine:**
  - **States:** `Idle → Preflight → Armed → Recording → Stopping → Finalizing → Completed`, plus the terminal states `Canceled`, `Discarded`, `Failed` and `Interrupted`.
  - **Transition table:** explicit, with every illegal transition rejected. One orchestrator thread owns all transitions; commands arrive through a queue.
  - **Preflight report:** each item has a status and a disabled reason. It checks:
    - the profile file (exists, identity matches the latest build, otherwise "re-inspect");
    - that an NVIDIA adapter is selected;
    - `frames.presentmon`;
    - ETW rights;
    - NVML (optional, in which case it is limited);
    - disk headroom of at least `spool_max + 512 MiB`;
    - the limits;
    - that no other capture is active.

    Preflight never launches anything.
  - **Arm:**
    - Takes a hardware snapshot.
    - Creates the pending session row and staging dir.
    - Starts the watcher.
    - Arm timeout: Armed → `Canceled` with reason `arm_timeout`.
  - **Recording start:**
    - Captures the origin QPC.
    - Starts PresentMon (`--process_id`), the sensors, attribution and the writer.
  - **Stop reasons:**
    - `user_stop`, `user_discard`
    - `target_exit` (wait on the process handle)
    - `record_limit`, `storage_limit`, `disk_full`
    - `provider_failure` (helper exit, schema mismatch or pipe break)
    - `suspend` (`PowerRegisterSuspendResumeNotification` callback)
    - `app_exit` (console control handler or app shutdown)
    - `rights_denied`
  - **On stop:** orderly provider stop, join all threads, a cleanup report (which handles, sessions and files were released), then finalize or discard.
  - **Discard** removes only this session's staging dir and its pending row.
  - **Events:** `CaptureStatus` snapshots are emitted at most 4 Hz. They carry the state, verified identity, attribution, elapsed time, received/lost/dropped counts, capability statuses and stop reason.
  - Capture **never** pauses, kills or changes the target.
- **B3.9 Detailed ETW trace (opt-in, a separate session kind `detailed`):**
  - **Disclosure:** before start, the user sees that ETW is system-wide, that events are filtered in memory to the target, and that nothing unrelated is persisted. The CLI requires `--detailed --accept-system-trace`.
  - **Sessions:** use the tiers in §3.4c. The token decides which tiers are attempted. A failure is recorded per tier, with the exact Win32 error.
    - **Tier U** (expected to work under Performance Log Users):
      - A real-time session `Ludoris-Detail-<id>`, with `EnableTraceEx2` on Microsoft-Windows-Kernel-File, -Kernel-Disk, -Kernel-Memory and -Kernel-Process.
      - Event IDs and keywords are chosen after TDH schema probing. Document the chosen event IDs.
      - This tier gives target-attributed file and disk I/O, and the thread map.
    - **Tier K** (admin only):
      - A separate `EVENT_TRACE_SYSTEM_LOGGER_MODE` real-time session `Ludoris-Kernel-<id>`.
      - Flags: `CSWITCH | DISPATCHER | THREAD | PROCESS | DISK_IO | DISK_IO_INIT | FILE_IO | FILE_IO_INIT | MEMORY_HARD_FAULTS`.
      - This tier gives per-thread CPU, ready time, wait states and hard faults.
    - **Tier P** (admin, with `SeSystemProfilePrivilege` enabled): add `PROFILE`. Without it, `etw.cpu_sampling = unsupported`.
    - Without Tier K, D03 and D07 stay `unavailable` with the reason "needs elevated detailed trace". D06 can still use Tier U I/O evidence.
  - **Consumer:** `OpenTraceW` and `ProcessTrace` on their own thread, with TDH decoding through a schema-cached decoder per (provider, opcode, version).
  - **Filtering:** keep a TID→PID map from thread events and rundown. Filter to the target PID and TIDs as early as possible; drop everything else in the callback.
  - **Aggregation into 10 ms bins:**
    - per-thread CPU time and ready time;
    - wait counts;
    - disk read bytes and latency (`HighResResponseTime`) for target-issued I/O;
    - file I/O operations;
    - hard faults (count and bytes).

    Per-thread totals are also kept.
  - **Shutdown:** read lost events and buffers via `ControlTraceW(QUERY)`. Stop only our own session handle. The default limit is 120 s. If rights are missing, the status is `denied` or `unsupported`; it never retries and never elevates.
  - **Persistence:** results are stored as sensor channels with scope `thread` or `process` and `source=etw`. Raw events are not retained.
  - **Replay path:** aggregator fixtures, labeled.
  - **Rights check:**
    - Validate Tier U under the user's normal (group-member) token.
    - Validate Tier K and Tier P once from an **elevated terminal that the user opens**, with consent. If the user declines, record the exact `StartTraceW` error and the limitation.
- **B3.10 CLI:**
  - `capture preflight --game <id> [--adapter <id>]`
  - `capture --game <id> [--adapter <id>] --conditions <json|@file> [--record-limit 1800] [--arm-timeout 600] [--interval-ms 1000] [--spool-max-mb 256] [--retain-raw] [--detailed --accept-system-trace] [--attach-pid <pid>] [--stream <id>] [--discard-on-interrupt]`
  - `sessions recover [<id>]`
  - Progress goes to stderr at most 1 Hz. The final JSON goes to stdout.
  - Ctrl+C means stop and save (partial, `user_stop`), unless `--discard-on-interrupt` is given.
- **Tests:**
  - **Unit:**
    - every state-machine transition, legal and illegal;
    - argv quoting;
    - v1 and v2 field maps;
    - missing columns, `NA`/blank values, duplicates and out-of-order QPC;
    - spool CRC and torn-tail recovery;
    - queue-overflow accounting;
    - spool-cap stop;
    - recovery matrix;
    - stop-reason mapping;
    - attribution decisions over fake PDH data.
  - **capture_replay:** labeled CSV fixtures through to normalized frames, including multi-stream input, frame types and dropped frames.
  - **capture_real** (needs rights). The **test harness** launches the renderer after arming; Ludoris never does. It checks:
    - an uncapped run;
    - a 60 fps capped run (median interval within ±2% of 16.667 ms);
    - stop on target exit;
    - explicit stop;
    - discard (asserts no staging or DB residue);
    - arm timeout (short timeout in the test);
    - a renderer **copy at a different path** with the same name is not matched;
    - attaching to an invalid PID;
    - attaching to a stale PID (spawn a renderer, let it exit, attach to the old PID, expect rejection);
    - a missing or tampered collector binary in a temp install layout gives `frames.presentmon` = `unavailable`;
    - **real denial:** launch PresentMon through `CreateProcessAsUserW` with a **restricted copy of our own token** that has Administrators and Performance Log Users set deny-only (this needs no privilege), and expect `denied`;
    - child crash: the test terminates the owned PresentMon PID, and the result is `provider_failure` with a partial report;
    - **timestamp alignment** against the renderer ground truth: frame count within ±1%, per-frame median |Δ present QPC| below 0.5 ms, median interval difference below 0.1 ms;
    - **attribution:** a renderer on the RTX 5090 gives `verified`; a renderer forced onto the AMD iGPU (`--adapter-vendor amd`) gives `not_nvidia`;
    - process CPU rises with `--cpu-work-ms`, and GPU busy and NVML utilization rise with `--gpu-load`, which verifies the workload controls externally.
  - **detailed_real:**
    - **Tier U**, under the group-member token: a renderer I/O burst at a known time appears in the target-attributed file and disk bins within ±50 ms of the ground truth.
    - **Tier K and Tier P**, from an elevated terminal the user runs: `--worker-load` shows per-thread CPU; hard faults appear when the renderer touches a fresh mapped file region; CPU samples are present.
    - A non-elevated attempt at Tier K reports `denied` and does not retry.
  - **Orphaned-session recovery:** start a capture, kill `ludoris-cli` from the test, restart it, and assert that only our recorded `Ludoris-PM-*` and `Ludoris-Detail-*` sessions are stopped. `logman query -ets` must be clean afterwards.
  - **detailed_replay:** aggregator fixtures.
  - Suspend and disk-full are covered by injected-event unit tests plus a documented manual check. Real suspend is not automated, to avoid disrupting the user.

**Exit B3:**
- Real renderer frame and sensor captures are stored on this host with the RTX 5090 verified.
- The error paths pass.
- Cleanup is verified: no leftover ETW sessions (`logman query -ets` shows none named `Ludoris*`), no child processes, no staging dirs.
- The detailed trace is validated, or blocked with the exact error recorded.

### B4: analysis (A1, A2)
*Re-read: METRICS_MEMORY.md and DIAGNOSTICS.md.*

- **B4.1 Frame metrics** (`metrics/1.0.0`, pure functions in `ludoris_analysis`). Selection is one verified stream, one domain and one contiguous selection. Rules for which intervals count:
  - Keep only finite, positive durations.
  - Exclude intervals that cross a segment gap, and the first interval if it is incomplete.
  - Never join across a process restart or a missing trace segment.
  - Never filter out slow frames.

  The formulas are verbatim from METRICS_MEMORY.md:
  - `n` = count of eligible intervals; active seconds = `Σd/1000`.
  - Average FPS = `1000·n/Σd`.
  - P50, P95, P99 and P99.9 use nearest rank: index `ceil(p·n)−1`.
  - 1% low = `1000/P99`, and is `Unknown` when n < 100. 0.1% low = `1000/P99.9`, and is `Unknown` when n < 1000.
  - Min and max.
  - Target budget: share of frames over budget, share of time over budget, and the count and duration of those frames.
  - Coverage = Σ eligible / selected segment duration, clamped, with an inconsistency flag.

  The outputs also include:
  - a histogram with 0.25 ms bins up to 100 ms, plus an overflow bin;
  - eligible and excluded counts by reason;
  - the algorithm version, domain, window and quality.

  The convention label `percentile_reciprocal` appears in every output and export.
- **B4.2 Downsampling:** min/max/mean/count buckets sized for the requested resolution, with gap flags. No smoothing.
- **B4.3 Hitch detector** (`hitch/1.0.0`):
  - The local median is taken over neighbors within ±1 s, excluding the current frame.
  - A frame is a hitch when `d ≥ max(1.5·budget, 2·median, 25 ms)` **and** `d > median + 3·max(MAD, 0.5 ms)`.
  - When the context is insufficient, the budget is used and the event is flagged `low_context`.
  - Events closer than 100 ms are merged. Single-frame hitches are preserved.
  - Each event stores its peak, start and end, excess duration, baseline, detector version and evidence.
  - Target misses are kept distinct from hitches.
- **B4.4 Sensor and memory analysis:**
  - Per channel and window: delta, peak, p50 and p95, a slope (Theil–Sen), and coverage.
  - Working set and private commit are reported separately.
  - Commit pressure and physical pressure are distinct.
  - The process page-fault counter is labeled "soft+hard mixed". Hard faults come only from ETW.
  - Device and process VRAM are labeled separately.
  - Correlation windows around hitches: ±2 s for 1 Hz data (labeled coarse) and ±100 ms for detailed bins.
- **B4.5 Windowing:** 5 s windows, each needing at least 60 valid frames and at least 90% temporal coverage. A window that fails is `not_evaluable`.
- **B4.6 Rule engine:**
  - `rules_config.json` (`ludoris.rules_config/1.0`) holds all thresholds, as listed below, and is stored with each analysis.
  - Each rule is a pure function `(WindowFeatures[], SessionContext, Config) → RuleOutcome{not_evaluable(reason) | not_triggered | triggered(classification, confidence, evidenceRefs, alternatives, retest, window coverage)}`.
  - **Confidence** is one of `Observed | Likely | Possible | Inconclusive | Unavailable`. It is raised to `Likely` only with several independent signals, or with a matched retest.
  - **Session aggregation:** a session gets a whole-session class only if at least 60% of the evaluable windows agree. Otherwise it is `mixed` or `inconclusive`.
  - **Rules:**

    | ID | Triggers on | Limits and notes |
    |---|---|---|
    | D01 GPU-limited | Median `GPUBusy/interval` ≥ 0.85 in uncapped windows, NVML util ≥ 90%, stream attributed. | Confidence drops when other processes show GPU Engine activity on the same LUID. `Likely` only with a repeated or matched lower-render-scale retest. |
    | D02 CPU-side | Median `GPUBusy/interval` ≤ 0.65, not capped, plus CPU-side corroboration (`CPUBusy` share or a detailed hot-thread/wait signal). | The retest (little change at lower resolution) can raise it to `Likely`. The text says "CPU-side (software or scheduling)" and never "upgrade your CPU". |
    | D03 hot thread | Detailed per-thread CPU near one core in slow windows. | Never names a "main thread". Without a detailed run it is `unavailable`. |
    | D04 RAM pressure | System available ≤ 10% or commit ratio ≥ 90%, sustained and overlapping slow windows. | ETW hard faults can raise it. |
    | D05 VRAM | Per-process dedicated usage near device capacity, **plus** residency or eviction evidence. | No eviction source exists, so it reaches at most an `Observed: low device VRAM headroom` concern and never "pressure". |
    | D06 storage stall | Detailed I/O latency or queue evidence around **repeated** hitches. | Baseline data only gives `Inconclusive` with "needs detailed run". |
    | D07 sync stall | Detailed wait or context-switch evidence, or a GPU-busy collapse during long frames. | |
    | D08 shader compile | — | Always `unavailable` (D-3). |
    | D09 retention | Private-commit growth across several comparable phases, above noise, with no plateau. | At most `Possible`. Never "leak". |
    | D10 thermal/power | NVML clock-event reasons (thermal, power cap, HW slowdown) sustained, clocks dropping, and slower matched frames. | |
    | D11 cap or vsync | More than 70% of intervals within ±3% of `1000/cap` or of the refresh period, with GPU headroom. | Capped windows are excluded from D01 and D02. |
    | D12 interference | Collector loss spikes, other-process GPU activity on the LUID (aggregated, never named), or a high system-minus-game CPU share. | |

  - Every finding stores:
    - the rule ID, version and config hash;
    - the evidence IDs;
    - supporting and contradicting evidence;
    - the limitations;
    - the alternatives;
    - one reversible retest;
    - a manual mitigation;
    - a plain-language explanation and a technical explanation.
  - The engine distinguishes `not_triggered` from `not_evaluable`. It never outputs "no bottleneck".
- **B4.7 Services:**
  - `DiagnosticService.analyze` is idempotent per algorithm version. It also provides `findings`, `explain(findingId)` (the full evidence chain) and `retests`.
  - Static-vs-runtime corroboration is matched by `build_id`. For example, an import of `d3d12.dll` plus a runtime present runtime of `DXGI` is recorded as corroboration evidence.
  - `SessionService` provides `list`, `get`, `metrics(domain, window)`, `timeline(channels, range, resolution)`, `evidence`, `delete` and `recover`.
  - `TimelineService` aligns the frame and sensor domains on session nanoseconds. Absent channels come back with a status, never as zeros.
- **B4.8 CLI:** `sessions list|show|analyze|metrics|timeline|findings|explain|evidence|delete`.
- **Tests:**
  - **metrics:**
    - the spec fixture `[10,20,20,50]` gives 40 FPS, P50 = 20, P99 = 50 and an `Unknown` 1% low;
    - a deterministic fixture of at least 1,000 frames (a shuffled permutation of known values) with exact ranks;
    - zero, NaN, ±inf and negative values;
    - duplicates, lost frames, out-of-order frames and long genuine spikes (kept);
    - multiple streams; display drops; generated frames (separate domain);
    - an **independent recomputation** in test code (a second naive implementation);
    - a cross-check of real-session results against the raw PresentMon CSV, reprocessed by a test-only script.
  - **hitch:** fixtures with known hitch placement, merge cases and low-context cases.
  - **diagnostics:** positive, negative and missing-data fixtures for each of D01–D12, plus these counterexamples:
    - a capped session (D11) is never D01;
    - an unrelated GPU workload lowers D01 confidence;
    - a single busy thread is never called "main";
    - aggregate VRAM never triggers D05 pressure;
    - static-only data never yields a bottleneck.
  - **diagnostics_real**, on recorded renderer sessions:
    - a GPU-heavy run gives D01;
    - a CPU-heavy run (`--cpu-work-ms` above the frame budget) gives D02;
    - a capped run gives D11;
    - an injected hitch gives events at the ground-truth times, within ±1 frame;
    - a detailed run with I/O bursts gives D06 evidence;
    - **determinism:** re-analyzing a reopened DB produces byte-identical findings JSON.

**Exit B4:** the unit and real analysis suites pass; a real session summary, timeline and evidence chain are available from the CLI; offline replay is deterministic.

### B5: comparison, prediction, export, overhead, E2E (P1, T1)
*Re-read: PREDICTION_ENGINE.md, DATABASE.md §interchange and TESTING.md.*

- **B5.1 Conditions and hardware canonicalization:**
  - **Comparison key:**
    - the core required match from PREDICTION_ENGINE.md;
    - collector config and version;
    - frame domain and algorithm.
  - **Hardware model IDs:**

    | Component | Identity fields |
    |---|---|
    | GPU | PCI vendor/device/subsys, VRAM bytes, form factor (desktop or laptop, from SMBIOS chassis type 3 plus battery presence) |
    | CPU | Brand, family/model/stepping, cores/threads |
    | RAM | Capacity, configured speed, module count |
    | Storage | Class (NVMe/SATA SSD/HDD) and negotiated link |

  - The **mismatch matrix** marks each field as `match | differs | unknown | confounder` (driver and OS are confounders).
- **B5.2 ComparisonService:**
  - `compareMeasured(A, B)` checks domain alignment, computes absolute and % deltas (a zero denominator gives `null` plus a reason), tail metrics, hitch count and time, and coverage.
  - It runs "one setting changed" detection. For non-equivalent runs it shows the differences and makes no causal claim.
  - Results persist in `comparison_runs`.
  - `listEligibleReferences(target)` lists the local references a target can be compared against.
- **B5.3 Reference interchange:**
  - Export and import `ludoris.reference/1.0` records with full provenance and redaction.
  - On import:
    - `origin=imported` and a provenance row with `verified=false` unless locally measured;
    - deduplication by SHA-256 of the canonical JSON;
    - transactional rejection of invalid records;
    - a 64 MiB cap and strict validation of units, counts, ranges, IDs and timestamps.
- **B5.4 PredictionService** (`predict/1.0.0`):
  - **Methods 1–4** exactly as in PREDICTION_ENGINE.md:
    1. Exact runs: observed points.
    2. Matched range: at least 3 independent runs gives a median and min–max; at least 10 runs adds p10–p90, labeled historical.
    3. Paired scaling: at least 3 training pairs per transition plus at least 1 held-out pair:
       - `k_med`, `k_lo` and `k_hi` from the training ratios;
       - the baseline median × `k_med`;
       - the range = [min × `k_lo`, max × `k_hi`], widened by the worst holdout relative error `e`;
       - quality gate: median error ≤ 10% and no holdout error above 20%; otherwise the estimate is withheld;
       - multi-component changes are refused.
    4. Insufficient evidence: the result lists exactly which evidence is needed.
  - **Statuses:** `measured_reference | estimated | insufficient_evidence | mismatch`.
  - "Meets target historically" holds only when the whole range is above the target; a range that straddles the target is `uncertain`. Average FPS and the 1% low are handled independently.
  - Persistence: `estimates` plus `estimate_sources`, with roles `baseline | train_a | train_b | holdout_a | holdout_b | matched_run`.
  - `reproduce(estimateId)` recomputes the estimate and asserts equality.
  - Candidate hardware without data gives `insufficient_evidence`, a compatibility list and the missing evidence. There is never a percentage gain.
- **B5.5 ReportService:**
  - Exports session reports, comparisons and estimates as:
    - JSON: `ludoris.report/1.0`;
    - CSV: frames and sensors;
    - HTML: self-contained, all text escaped, inline SVG charts drawn from downsampled data.
  - Redaction is on by default; `--include-paths` opts out for the user's own exports.
  - Estimates go in a separate object from measured data.
- **B5.6 CLI:**
  - `compare --baseline <id> --candidate <id>`
  - `estimate --config <json|@file> --conditions <json|@file> [--target-fps]`
  - `estimate reproduce <id>`
  - `references list`
  - `import --file`
  - `sessions export <id> --format json|csv|html --out <path> [--include-paths]`
  - `sessions retest-plan <id>`
- **B5.7 E2E** (`tools\e2e.ps1`, CTest label `cli_e2e`), using a fresh data dir and the renderer as the self-owned "game". The steps are:
  1. `games add`
  2. `inspect`
  3. `hardware snapshot`
  4. `capture` (arm; the script launches the renderer; it exits; the capture stops)
  5. `analyze`
  6. `timeline`
  7. `findings`
  8. `retest-plan`
  9. Retest captures with a render-scale change
  10. `compare`
  11. `estimate`: first `insufficient_evidence`, then, after 3 baseline runs, 3 training pairs and 1–2 holdout pairs, `estimated` or honestly withheld
  12. `export` (JSON, CSV and HTML)
  13. `import` into a second fresh data dir
  14. Reopen, `maintenance check` (integrity), `sessions show` on the imported record (labeled imported)
- **B5.8 Overhead** (`tools\overhead.ps1`; results in `docs\validation\overhead.md`):
  - **Fixed parameters:** renderer at a representative load (about 165–240 fps, uncapped), 1280×720, a fixed seed, 20 s warmup and 90 s steady segments.
  - **Pairs:** at least 5 off/on pairs in balanced, randomized order.
  - **Capture-off measurement** comes from the **renderer ground truth only**.
  - **Measured:**
    - the median paired % change in average FPS and the 1% low;
    - hitch counts;
    - Ludoris plus PresentMon CPU core-equivalents and working set, sampled externally by the script through `Get-Process` at 1 Hz;
    - disk bytes written;
    - trace loss.
  - Lightweight and detailed tracing are run separately.
  - Also check that an idle Ludoris has no watcher or sampler threads: `doctor --idle-check` lists the threads, and there is a no-capture-active assertion.
  - Results are compared against TESTING.md's goals, and inconclusive results are labeled as such.
  - A **30-minute capture** verifies bounded spool, memory and disk, then cleanup.
- **Tests (prediction label):**
  - the spec fixture: baseline `[50,52,54]` and training ratios `[1.20,1.25,1.30]` give a predicted median of 65 and a pre-widening range of `[60, 70.2]`;
  - cold start; an exact match; a missing build;
  - desktop vs laptop; a VRAM variant;
  - preset, DLSS and FG mismatches;
  - too few samples; imported provenance;
  - a failed holdout; caps; units;
  - multi-component refusal;
  - JSON round-trip; reproduce from the stored match list;
  - **real** repeated renderer runs for method 3.

**Exit B5:** E2E passes; numeric fixtures pass; a real retest comparison works; the missing-evidence paths work; overhead is characterized.

### G1: backend completion gate
*Re-read: TESTING.md "Mandatory backend gate" and IMPLEMENTATION_PLAN.md.*

1. Run `tools\test.ps1 -Suite all` in `x64-release` **and** `x64-asan` (the ASan run covers the unit and replay suites).
2. Run `tools\e2e.ps1`, `tools\overhead.ps1` and the 30-minute run.
3. Write `docs\validation\backend-gate.md` with:
   - a per-requirement table (S1, H1, C1, C2 baseline, A1, A2, P1, DB1, T1), giving for each the implementation files, the tests (name, count, result), the real-hardware evidence (session IDs and numbers) and the capability statuses;
   - the commands, the machine and tool versions;
   - the overhead table;
   - the optional capabilities that are unvalidated, each with its exact blocker.
4. Any core failure blocks the gate. Fix it and re-run.
5. A core provider that never captured real frames or hardware on this host is a **blocker**, not a pass.
6. Set `IMPLEMENTATION_STATUS.md` to `G1 = PASSED` with a link to the document.
7. Post a short gate summary to the user in chat. Then **continue to U1** (passing the gate is not a stopping point), unless the user asks to pause.

### U1: desktop UI, after G1 only
*Re-read: SCREENS.md, IMPLEMENTATION_PLAN.md §UI, all 20 PNGs, Ludoris.pdf and `catalogue-source.html`. The latest designs are 01, 02 and 18.*

- **Build:**
  - Add the vcpkg `desktop` feature (qtbase and qtsvg). Fallback: aqtinstall prebuilt Qt with the same version, documented.
  - Add the target `ludoris-desktop` (`WIN32` subsystem, `ludoris.exe`), linking `ludoris_application` plus `Qt6::Widgets`, `Qt6::Svg`, `Qt6::Gui` and `Qt6::Core`.
  - Use `qt_standard_project_setup()` and the high-DPI defaults (PerMonitorV2).
  - Run `windeployqt` at package time.
- **Architecture:**
  - `AppController` owns the `Application` facade.
  - Service calls run on a worker `QThread` with a job queue. Results are posted back with `QMetaObject::invokeMethod(Qt::QueuedConnection)`.
  - The UI never calls vendor code, parses CSV or runs SQL.
  - Capture events are throttled to at most 4 Hz.
  - Views use model/view:
    - `GameLibraryModel` (a `QAbstractListModel` with roles) behind **one** `QSortFilterProxyModel`, shared by a grid `QListView` (IconMode, custom delegate, uniform item sizes, virtualized) and a list `QTableView`, with **one shared selection model**. This preserves search, filter, sort and selection across layout switches.
    - `SessionListModel` and `EvidenceModel` (tree).
  - Cover images load lazily through a small LRU pixmap cache. A missing cover gets a neutral fallback tile with the title's initials.
- **Theme:**
  - Tokens from the catalogue: `--bg #101316`, `--p #191D20`, `--line #303539`, `--t #F4F6F7`, `--s #AFB9C1`, `--g #C0F572` (lime action), `--b #86C5FF` (estimate), `--o #FFB270` (warning or uncertainty) and `--v #C0ABFF` (trace).
  - Radii are 5, 7, 9 and 13 px.
  - Fonts: Segoe UI, with Semibold headings, tabular figures through `QFont::setFeature("tnum")`, and Consolas for monospace.
  - Layout: a 56 px top bar, a 210 px nav and 32 px content padding, at a 1360×790 reference size.
  - Use a central QSS plus a `QPalette`. Color is always paired with text or a symbol.
- **Components:**
  - `TopBar` (logo from `ludoris-mark.svg`, breadcrumb, selected-GPU chip, window controls)
  - `SideNav`, with the capture-state footer
  - `Card`, `Badge` (Detected, Unknown, Likely, Possible, Selected, Read only, Estimate, Limited evidence …)
  - `ToggleSwitch` (keyboard-accessible, a checkable button)
  - `PrimaryButton`, `SecondaryButton`, `LinkButton`
  - `SegmentedControl` (Grid/List), `SearchField`, `FilterDropdown`, `SortDropdown`
  - `KeyValueRow`, `StatTile`
  - Custom charts:
    - `FrameTimeChart`: requests min/max buckets for the viewport width from `TimelineService`; draws the target line, spike markers and gap shading.
    - `SyncTrackChart`: multiple tracks, a shared time axis, a selection cursor, and an "unavailable" track state.
    - `RangeBar`: a measured point is a solid lime bar, an estimate range is blue, and no match is shown as text.
    - `DeltaBars`: for the retest comparison.
  - `Drawer`: a right-side overlay. `Esc` closes it and focus returns to the originating item.
- **Screens.** Each is bound to real services. Each implements its loading, empty, error, unavailable and partial states.

  | Screen | Bound services and behavior |
  |---|---|
  | 01/02 Library | `ProfileService.list` and the latest summary; persisted layout, sort and filter; count badge; the footer link "Session history"; the action row |
  | 18 Drawer | `get` plus the latest session; View session report; Game profile |
  | 19/20 | Filtered and no-matches states; a single "Clear search and filters" action |
  | 03 Add game | Native `QFileDialog`, for a file or folder; candidate picker for folders; remember-path toggle (consent); inspect; cancel; error states |
  | 04 File inspection | Inspection evidence rows with Detected, Unknown and Partial; an evidence side card; links |
  | 16 Structure and evidence | A subsystem list and an evidence tree (module → functions), with evidence IDs; deep-analysis availability and its run button (with confirmation, cancel and progress) |
  | 05 Hardware | Snapshot cards; adapter selector (all NVIDIA adapters); sources and capabilities; the "Snapshot taken on request" footer |
  | 06 Before you play | `TestConditions` editor (each field manual, detected or unknown); `PredictionService` range or **"No comparable sessions: record a baseline"**, with no numbers; reliability text; target |
  | 07 Capture setup | Preflight items with disabled reasons; scopes as toggles (frame timing is required; hardware counters; detailed tracing, which needs disclosure acceptance; stop on exit); During-play facts; Arm and Cancel |
  | 08 Tray | `QSystemTrayIcon` with state icons for Idle, Armed, Recording and Finalizing (the logo plus a status dot). A click opens a user-invoked panel (`Qt::Tool` frameless) with the game, elapsed time, stop conditions, **Stop & review** and **Discard**. The panel never shows automatically and never sends toast notifications. |
  | 09 Session report | Stat tiles; frame-time chart; run summary (GPU busy median, VRAM peak with its scope label); top finding with "Inspect hh:mm:ss" |
  | 10 Trace inspector | Synchronized tracks; 4 s window, zoom and pan; event selection; selected-frame panel; "what coincided" and "possible cause" text from findings; detailed vs baseline label |
  | 11 Findings and retest | Finding list with confidence badges; next test; Plan a retest (persists conditions and pre-fills capture setup) |
  | 12 Compare builds | Candidate list from snapshots, imported references and manual entries; measured, range or no-match rows; fixed components; "what changes"; missing results |
  | 13 Limited mode | Capability and error objects; available offline functions; no retry loop |
  | 14 Preferences | All toggles wired (D-1 disabled with its reason); retention and purge; "Local only" |
  | 15 Session history | Grouped by route; baseline, detailed and retest labels; compare, inspect, review; delete and export |
  | 17 Retest comparison | Measured A/B deltas; "one setting changed"; conclusions only as supported |

- **Window:** frameless per D-5, with min, max and close. On close during an active capture, show a dialog: **Stop & save / Discard / Minimize to tray / Cancel**. If `run_after_close` is on, close hides to the tray.
- **Accessibility:**
  - Full keyboard navigation, with a defined tab order per screen.
  - Visible focus rings (a 2 px lime outline).
  - Accessible names on every control.
  - `Esc` closes drawers and dialogs.
  - Arrow keys work in grid and list.
  - No focus stealing: never call `activateWindow()` while a capture is Recording.
- **Screenshot harness:**
  - A dev-only `ludoris.exe --dev-screenshots <outdir> --data-dir <dir> --size 1360x790 --scale 1|1.25|1.5|2`, compiled only when `LUDORIS_DEV_TOOLS=ON`, which is not set in the release package.
  - It renders each screen from **real recorded renderer sessions** in a dev data dir, with the screen banner "DEV DATA".
  - Compare the screenshots visually against the reference PNGs and log the differences and fixes in `docs\validation\ui-validation.md`.

### U2: gameplay lifecycle and review
- A full UI capture against the renderer: arm in the UI, the script launches the renderer, the app minimizes to the tray (preference), the tray shows Recording, **Stop & review** from the tray, then finalization, then the report opens.
- Verify:
  - no focus change, checked with the foreground-window HWND before and after, sampled by the test script;
  - no overlay windows;
  - UI CPU while minimized is negligible (measured);
  - events are throttled;
  - charts are downsampled.
- Re-run the full CLI suite, then the UI E2E and the overhead test with the UI minimized.
- Record the DPI checks at 100, 125, 150 and 200%, long titles, missing artwork, and keyboard-only operation.

### R1: release
- **Packaging:** `tools\package.ps1` uses CPack's ZIP generator to build `Ludoris-<ver>-win64.zip`, containing:
  - `ludoris.exe` and `ludoris-cli.exe`;
  - the Qt DLLs and plugins from windeployqt (`--release --no-translations --no-system-d3d-compiler`; drop `opengl32sw`);
  - the VC++ runtime DLLs copied app-local from `VC\Redist\MSVC\<ver>\x64\Microsoft.VC145.CRT` (redistributable under the VS license; confirm the folder name locally);
  - `collectors\PresentMon\` (binary plus LICENSE) and `ghidra\LudorisExport.java`;
  - `docs\` (user guide, LIMITATIONS, THIRD_PARTY_NOTICES with the full texts: Qt LGPLv3 plus a source-offer link, SQLite, nlohmann, CLI11, csv-parser and PresentMon MIT);
  - `README.txt`.
- The package is **unsigned**, and this is stated.
- There is no installer unless §2.7 was approved. "Uninstalling" means deleting the folder. `ludoris-cli maintenance purge --all` removes app data on request. Game files are never touched.
- **Smoke test** (`tools\smoke.ps1`):
  1. Extract the ZIP into a fresh temp dir.
  2. `ludoris-cli doctor --json` with a fresh `--data-dir`.
  3. `ludoris.exe --smoke` (launch, show the main window, load an empty library, exit 0).
  4. A capture smoke against the renderer.
  5. Verify that nothing was written outside the data dir and the temp dir.
- **Docs:**
  - `docs\user-guide.md`: sample-free first-run steps, prerequisites (NVIDIA driver, Performance Log Users), the percentile convention, estimates, and how to gather comparable runs;
  - `docs\LIMITATIONS.md`;
  - `docs\cli.md`;
  - `docs\architecture.md`;
  - `docs\validation\release.md`.
- **Final report to the user**, per IMPLEMENTATION_PLAN.md "Final response":
  - commands and paths;
  - gate evidence;
  - test counts;
  - measured overhead;
  - limitations;
  - deviations.

---

## 7. Self-owned test renderer: `tests\renderer\` → `ludoris-test-renderer.exe`

- **Graphics:**
  - D3D11 with a DXGI flip-model swapchain (`FLIP_DISCARD`), windowed only, never exclusive fullscreen.
  - The window is shown with `SW_SHOWNOACTIVATE` so tests don't steal focus.
  - The scene is original procedural geometry (instanced quads and rings).
  - The GPU load is a fullscreen pixel shader with an ALU loop of `--gpu-load N` iterations.
  - HLSL is compiled at build time with `fxc` (SM 5.0) into embedded bytecode.
- **Command-line options:**

  | Group | Options |
  |---|---|
  | Adapter | `--adapter-luid <hex>`, `--adapter-index <n>`, `--adapter-vendor nvidia\|amd\|any` |
  | Output | `--width`, `--height` (default 1280×720), `--render-scale 0.25–2.0` (renders offscreen at the scaled size, then blits) |
  | Pacing | `--present-interval 0\|1`, `--cap-fps <f>` (a limiter on a high-resolution waitable timer) |
  | Timing | `--duration-s <s>` (≤ 1800), `--seed` |
  | CPU | `--cpu-work-ms <m>` (QPC-timed busy work on the main thread), `--worker-threads <k> --worker-load-ms <m>` |
  | I/O | `--io-dir <temp> --io-burst "<t_s>:<MB>,…"` (≤ 512 MiB fixture created at start; unbuffered aligned reads at the given times; deleted on exit) |
  | Hitches | `--hitch "<t_s>:<ms>,…"` (busy-spin at the given times) |
  | Memory | `--alloc churn:<MBps>\|retain:<MB_per_min>:<cap_MB>` (cap ≤ 1 GiB) |
  | Scenario | `--scenario <json>` (phases combining the above) |
  | Ground truth | `--ground-truth <csv>` |

- **Ground truth** is written as `frame,qpc_before_present,qpc_after_present,cpu_work_ms,phase,marker` and flushed at exit. It is test-only and never read by production code.
- **Safety:**
  - All limits are capped.
  - The window close button or `Esc` exits.
  - No fullscreen and no exclusive input.
  - Memory and the I/O fixture are bounded and cleaned up.
- **Verification:** B3 tests prove externally that `--gpu-load` raises GPU busy, that `--cpu-work-ms` raises process CPU, and that the I/O and hitch markers appear in the traces.

---

## 8. Test organization

| CTest label | Contents | Needs |
|---|---|---|
| `unit` | Domain, platform helpers, parsers, state machine | — |
| `storage` | DB, migrations, owned paths, purge | — |
| `static` | PE parser, inspection, rules, non-mutation | Compiled PE fixtures |
| `inventory` / `inventory_real` | Fakes / real host snapshot cross-checked with nvidia-smi | `_real`: NVIDIA GPU |
| `capture_replay` / `capture_real` | CSV fixtures / live PresentMon with the renderer | `_real`: ETW rights |
| `detailed_replay` / `detailed_real` | Aggregator fixtures / live kernel ETW | `_real`: ETW kernel rights (may need elevation) |
| `metrics`, `diagnostics`, `prediction` | Algorithm fixtures and the spec numeric fixtures | — |
| `diagnostics_real` | Analysis of recorded renderer sessions | Recorded sessions |
| `deep_real` | Ghidra on a self-owned fixture | Ghidra and JDK |
| `cli_e2e` | `tools\e2e.ps1` | ETW rights |
| `overhead` | `tools\overhead.ps1` (manual or long) | ETW rights |
| `ui` (U1+) | Model and proxy tests, screenshot harness | Qt |
| `package` (R1) | `tools\smoke.ps1` | The package |

- `tools\test.ps1 -Suite fast` runs the suites that need nothing.
- `-Suite real` checks the prerequisites first. A missing prerequisite produces **SKIPPED(reason)**.
- For the core requirements, the **gate does not accept skips**.

---

## 9. Risk register

| Risk | Mitigation |
|---|---|
| No ETW rights (current state) | §2.1 user action; preflight shows `denied` with remediation; the restricted-token test proves the denial path. |
| The PresentMon CLI or CSV schema differs from the docs | Pin the version. Detect the field map from the header and test it against both v1 and v2 fixtures. Verify with `--help`. Fail with `schema_mismatch`, never by guessing. |
| Graceful PresentMon stop from a hidden child | Strategy per §3.4a, with a tested fallback to terminating the owned helper, and the stop marked `forced`. |
| NVML symbol or behavior differences on driver 621.47 with Blackwell | Every symbol is optional, and each function's return status is recorded. |
| PDH GPU counter instance naming | Use English counter APIs, a tested instance-name parser for `pid_<p>_luid_0x<hi>_0x<lo>_phys_<n>_eng_<m>_engtype_<t>`, and re-expansion. |
| Kernel ETW (Tier K/P) needs full admin; Microsoft docs say so | Tier U provides I/O evidence without elevation. Tier K/P is validated once elevated with consent; otherwise D03 and D07 stay `unavailable` with a reason, and the baseline workflow is unaffected. |
| A killed PresentMon leaves its ETW session running | Session names are recorded in `operations`. The fallback stop and startup recovery stop only our own named sessions, and a test asserts `logman query -ets` is clean. |
| `MsCPUBusy`/`MsGPUBusy` written as 0 when missing | Zero-as-missing rule plus a fixture test. Never compute ratios from those zeros. |
| One CSV row per display instance | Collapse by `(SwapChainAddress, PresentId)` using `--write_display_metadata`, with a fixture test. |
| vcpkg picks MSVC 14.44 instead of 14.50 | Overlay triplet with `VCPKG_PLATFORM_TOOLSET v145`, verified in the logs. |
| The vcpkg Qt 6.12 build fails or takes too long | Enable vcpkg binary caching. Fallback: aqtinstall prebuilt `msvc2022_64` 6.12.1 (v14x ABI-compatible; no `/GL`; final link with 14.50), documented. |
| Ghidra writes into the user profile | Redirect with `JAVA_TOOL_OPTIONS` (settings, cache and tmp dirs), a before/after directory snapshot test, and `-log`/`-scriptlog`. |
| The test renderer cannot emulate frame generation | D-6: labeled replay fixtures; optionally a real game with authorization. |
| Anti-cheat titles deny `PROCESS_QUERY_LIMITED_INFORMATION` | This is the expected limited mode (screen 13), with no retries. |
| Heuristic thresholds | Everything lives in `rules_config.json` and is versioned. Calibrate on renderer runs, documented as initial heuristics. |
| Overall scope and context limits | Work WP by WP. Keep `IMPLEMENTATION_STATUS.md` current so a fresh session can resume. Commit per WP. |

---

## 10. Requirement traceability (phase → requirement → primary evidence)

| Req | Phase | Primary evidence |
|---|---|---|
| DB1 | B1 (+B3.7, B5.3) | `storage` suite, recovery matrix, import/export redaction round-trip |
| H1 | B1.7 | `inventory_real` with independent nvidia-smi cross-check; the hybrid-GPU mapping |
| S1 | B2 | `static` suite, dumpbin cross-check, non-mutation, deep adapter or its reason |
| C1 | B3.2, B3.7, B3.8 | State-machine units, `capture_real` lifecycle/error/cleanup tests |
| C2 | B3.4–B3.6, B3.9 | `capture_real` alignment vs ground truth, attribution, `detailed_real` |
| A1 | B4.1–B4.5 | `metrics` fixtures plus independent recompute, real-session cross-check |
| A2 | B4.6–B4.7 | `diagnostics` D01–D12 matrix plus counterexamples, `diagnostics_real` |
| P1 | B5.1–B5.4 | `prediction` fixtures (spec numbers), real paired renderer runs, reproduce |
| T1 | B0, B5.7–B5.8, G1 | Scripts, E2E, overhead, `backend-gate.md` |
| UI-01…UI-20 | U1–U2 | Screen-to-service bindings, screenshots, `ui-validation.md` |
| R1 | R1 | Package, smoke test, `release.md` |

---

## 11. Expected limitations (to confirm or retire during implementation)

- **Detailed kernel tracing** (Tier K/P: per-thread scheduling, hard faults, CPU sampling) requires Ludoris to be run elevated by the user. Without it, D03 and D07 are unavailable. Tier U file and disk evidence works with Performance Log Users.
- **Baseline capture** requires Performance Log Users membership (or an elevated run). Without it, the app runs in limited mode (screen 13).
- **D08 shader compilation** is always unavailable (D-3). **D05** can never assert VRAM pressure without eviction or residency data.
- **Frame-generation classification** is unavailable with PresentMon 2.6.1 (D-6).
- **Board-level GPU sensors** are not game-exclusive. Each is labeled with its scope.
- **Memory channel mode** cannot be verified, so it is reported as Unknown.
- **The package is unsigned.** There is no clean-VM test on Windows 11 Home (D-4).
- **Prediction** is limited to evidence that was actually measured or imported. There is no spec-based FPS for unseen hardware.
- **No launcher following** (D-2).
