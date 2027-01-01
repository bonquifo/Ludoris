# Ludoris: agent instructions

Ludoris is a native Windows 11 x64 desktop app for PC gamers. A player picks an installed game, inspects its executable read-only, snapshots their hardware, records a gameplay session (frames via PresentMon plus NVML/Win32 sensors), and gets deterministic, evidence-backed findings, comparisons and estimates. The stack is C++20, MSVC 14.50 (VS 2026), CMake/CTest, vcpkg, SQLite, and Qt 6 Widgets (UI phase only).

## Where things are
- **Spec (authoritative):** [docs/handoff/CLAUDE.md](docs/handoff/CLAUDE.md) and `docs\handoff\docs\ludoris\*.md`. This is a hash-verified verbatim copy of the original handoff. Never edit it.
- **Execution plan:** [docs/plan/MASTER_PLAN.md](docs/plan/MASTER_PLAN.md). Follow its phases (B0 → B5 → G1 → U1 → U2 → R1) and work packages in order. All are complete.
- **Current work:** [docs/plan/GAME_SUMMARY_PLAN.md](docs/plan/GAME_SUMMARY_PLAN.md) (a standard summary at the top of the game page: limit, goal and steadiness, ceilings, bottlenecks, temperature and power, parts below their rating, a shipped processor table). Implemented 2026-12-31 and checked without real games
  ([docs/validation/game-summary.md](docs/validation/game-summary.md)); the live test is the user's.
- **Previous work:** [docs/plan/GAME_PAGE_PLAN.md](docs/plan/GAME_PAGE_PLAN.md) (official title and launcher on cards, one game page with tabs, a game analysis built from all of a game's recordings, the most that can be learned about Unity and Unreal games from outside, recent sessions of all games, anti-cheat check with careful mode, a 3D model of the PC on My hardware (own renderer on QRhiWidget), and a recording's system flow on the game page). Implemented 2026-12-30 and checked without real games
  ([docs/validation/game-page.md](docs/validation/game-page.md)); the live test is the user's.
- **Previous work:** [docs/plan/GAME_INSIGHT_PLAN.md](docs/plan/GAME_INSIGHT_PLAN.md) (learn how every game works from the outside: frames shown, threads, memory, loading, settings, guided experiments). Implemented 2026-12-29 and checked without real games
  ([docs/validation/game-insight.md](docs/validation/game-insight.md)); the live test and the elevated probes are the user's. The earlier [docs/plan/GAME_ANALYSIS_PLAN.md](docs/plan/GAME_ANALYSIS_PLAN.md) (WP1 to WP5) is done; its live test with real games is the user's.
- **Living status:** `IMPLEMENTATION_STATUS.md`. Read it first in every session, and update it after every work package with commands and actual results.
- **Validation evidence:** `docs\validation\`.

## Non-negotiables (summary; the spec has the full rules)
- **Backend first.** No Qt target, widget or UI file until `IMPLEMENTATION_STATUS.md` records **G1 = PASSED**.
- **Production code:**
  - No mock data, fake telemetry, hardcoded FPS or sensor values, stubs or placeholder controls in `src\`.
  - Fakes live only in `tests\`, behind interfaces.
  - `tools\check-placeholders.ps1` must pass.
- **Runtime behavior:**
  - No AI/ML, LLM, network or cloud at runtime.
  - From REA, only the two file-reading commands named in GAME_ANALYSIS_PLAN.md (user decision 2026-12-23).
  - The portable ZIP includes Ghidra and a JDK (Eclipse Temurin 25) so deeper analysis needs no setup, trimmed by
    leaving files out, never by changing them (user decision 2026-12-24). Nothing is downloaded at runtime.
  - Never read the running game's memory, even read-only (user decision 2026-12-27). Learn from the outside instead:
    a game's own settings file is read read-only, keeping only recognized keys (D-11), and the game's threads are
    opened only with `THREAD_QUERY_LIMITED_INFORMATION`, skipped for games with anti-cheat evidence (2026-12-28).
  - Monitor only after an explicit arm, or while the player has turned on "Watch for game launches" (off by default;
    user decision 2026-12-23). While watching, Ludoris may ask about a full-screen program that is not in the library, and
    adds it only on the player's yes (user decision 2026-12-23).
  - No injection, hooks, debugger, game memory reads, focus stealing, input or screen recording, kernel drivers or anti-cheat bypass.
  - No overlays, except Ludoris's own optional in-game readout: off by default, a separate click-through window,
    nothing injected into the game (user decision 2026-12-23).
  - Never change game, driver or OS settings.
- **Launching:** never launch a game. Tests launch only the self-owned `ludoris-test-renderer.exe`. `CaptureService` never launches the target.
- **Elevation:** never elevate, prompt for UAC, install services or grant privileges. Missing rights surface as explicit `denied` or `unsupported` states, with no retry loops.
- **Data:**
  - Data stays local.
  - Dev and test runs use `--data-dir C:\Ludoris\.data\<name>` or temp dirs, never the real `%LOCALAPPDATA%\Ludoris`.
  - No sample games or fictional measurements in any production store.
- **Values:** a missing value is `null` with a status, never 0. Every finding and estimate carries provenance and uncertainty.

## User decisions (2026-12-21; details in MASTER_PLAN §2.0)
- At most **2 subagents at a time**.
- Installing dev tools, JDKs and SDKs that add value is **pre-authorized**. Record each in `docs\dev\ENVIRONMENT.md`.
- The user allows **one** elevated run. Consolidate all admin-only steps into `tools\elevated-setup.ps1` (end of B3) and ask the user to run it.
- The repo is **public on GitHub**. Commit and push per work package. Never commit secrets, personal paths, usernames, `.data\`, build outputs or third-party binaries. Run `tools\check-publish.ps1` before pushing.
- The user tests live games personally. Claude never launches, inspects or captures a real game.
- Installer work is deferred until the user reviews the finished product. R1 delivers the portable ZIP only.

## Stop and ask the user before
- Anything requiring elevation or group membership beyond that one consolidated run.
- Inspecting or capturing a real game.
- Any spec deviation not listed in MASTER_PLAN §3.3.
- Destructive actions outside `C:\Ludoris\` or Ludoris-owned data dirs.
- A core gate criterion that cannot be met on this machine.

## Host facts
- AMD Ryzen 9 9950X, 125.6 GiB RAM.
- RTX 5090 (driver 621.47) **plus an AMD iGPU**, so this is a real multi-adapter host.
- 3× NVMe drives.
- Windows 11 Home build 26300. The user is a non-elevated admin.

## Commands
Commands are filled in during B0. Keep this section accurate.
- Environment: `powershell -File tools\dev-env.ps1`
- Bootstrap dependencies: `powershell -File tools\bootstrap.ps1` (PresentMon, REA, and Ghidra with its JDK; about 800 MB of downloads)
- Build: `powershell -File tools\build.ps1 -Preset x64-debug` (also `x64-release`, `x64-asan`)
- Desktop: `powershell -File tools\build.ps1 -Preset x64-release-desktop` (`x64-desktop-dev` adds the screenshot harness: `ludoris.exe --data-dir <dir> --dev-screenshots <outdir>`; never packaged)
- Test: `powershell -File tools\test.ps1 -Preset x64-debug -Suite fast|real|all`
- End-to-end: `powershell -File tools\e2e.ps1`
- Game summary on the test renderer: `powershell -File tools\summary-real.ps1` (about 12 minutes)
- Processor table (development only; no network): `powershell -File tools\hardware-table\update.ps1 -Workbook <processor specs .xlsx>`
- UI capture lifecycle: `powershell -File tools\ui-lifecycle.ps1` (add `-CloseWhileRecording`; needs the `x64-desktop-dev` build)
- Overhead: `powershell -File tools\overhead.ps1`
- Package: `powershell -File tools\package.ps1` (ZIP under `out\package\`), then `powershell -File tools\smoke.ps1` (needs the Unity fixtures)
- Unity fixtures for game code tests: `powershell -File tools\build-unity-fixture.ps1` (builds are only read, never started)
