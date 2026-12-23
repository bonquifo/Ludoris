# Ludoris

A native Windows 11 desktop app for PC gamers (NVIDIA GPUs). Pick an installed game, inspect its executable read-only, snapshot your hardware, record a normal gameplay session, and learn what limited performance and why. Everything is deterministic, evidence-backed and local. There are no AI/ML models, no cloud and no uploads.

**Status:** version 0.1.0 is feature complete and unit, end-to-end and interface tested against its own test renderer. **No real game has been recorded yet**; see [what is not validated](docs/LIMITATIONS.md) and [IMPLEMENTATION_STATUS.md](IMPLEMENTATION_STATUS.md).

## Build and package
Needs Windows 11 x64, Visual Studio 2026 (MSVC 14.50) with CMake.
```
powershell -File tools\bootstrap.ps1
powershell -File tools\package.ps1     # portable ZIP in out\package
```

## Principles
- Monitor only after you explicitly arm a capture, or while you have "Watch for game launches" turned on. No injection,
  hooks, input or screen recording. The optional in-game readout is Ludoris's own window, off by default.
- Missing data is shown as unavailable, never as zero. Every finding carries its evidence and uncertainty.
- No exact FPS promises from an executable. Estimates come only from comparable measured sessions.

## Documentation
- [User guide](docs/user-guide.md), [command line](docs/cli.md), [limitations](docs/LIMITATIONS.md), [testing your own games](docs/live-game-testing.md), [architecture](docs/architecture.md)
- [Product and engineering spec](docs/handoff/CLAUDE.md) (hash-verified copy of the original handoff)
- [Master implementation plan](docs/plan/MASTER_PLAN.md)
- [Agent instructions](CLAUDE.md)

## Stack
C++20, MSVC, CMake/CTest, vcpkg, SQLite, PresentMon (frame capture), NVML (GPU sensors), Qt 6 Widgets (desktop app).
