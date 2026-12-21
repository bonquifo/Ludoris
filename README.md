# Ludoris

A native Windows 11 desktop app for PC gamers (NVIDIA GPUs). Pick an installed game, inspect its executable read-only, snapshot your hardware, record a normal gameplay session, and learn what limited performance and why. Everything is deterministic, evidence-backed and local. There are no AI/ML models, no cloud and no uploads.

**Status:** under active development. See [IMPLEMENTATION_STATUS.md](IMPLEMENTATION_STATUS.md) for what works today and what is validated.

## Principles
- Monitor only after you explicitly arm a capture. No injection, hooks, overlays, input or screen recording.
- Missing data is shown as unavailable, never as zero. Every finding carries its evidence and uncertainty.
- No exact FPS promises from an executable. Estimates come only from comparable measured sessions.

## Documentation
- [Product and engineering spec](docs/handoff/CLAUDE.md) (hash-verified copy of the original handoff)
- [Master implementation plan](docs/plan/MASTER_PLAN.md)
- [Agent instructions](CLAUDE.md)

## Stack
C++20, MSVC, CMake/CTest, vcpkg, SQLite, PresentMon (frame capture), NVML (GPU sensors), Qt 6 Widgets (UI phase).
