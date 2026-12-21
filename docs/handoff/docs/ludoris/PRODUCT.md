# Ludoris product brief

## What a player should learn

"Will this game hold 60 FPS at 4K on my PC? What caused that hitch? Would changing a setting or replacing a component help?"

An average FPS score across unrelated titles cannot answer these questions. Ludoris should explain a particular game's behavior on a particular PC, in a particular scene, at recorded settings. A game can be GPU-limited for most frames and still experience an occasional CPU or storage-related stall.

## Intended workflow

1. **Choose a game.** Add one executable or installation folder. Show the scope before reading it. Save its path only with consent. Never launch a game because someone opened a profile.
2. **Inspect files on demand.** Collect file version, platform, imports, engine hints and resource metadata when available. Attach an evidence record to each observation. Keep slow work cancelable and defer it during play. Only analyze software the user is authorized to examine. Skip protected content.
3. **Check the PC.** Snapshot CPU, NVIDIA GPU, system RAM, video memory, storage and display. Distinguish maximum interface capability from negotiated state. Associate snapshots with sessions so later upgrades do not rewrite history.
4. **Assess readiness.** Capture the intended resolution, quality preset, upscaling, frame generation, ray tracing and target. When a setting cannot be detected, invite manual entry or show Unknown. If matched reference sessions do not exist, offer a baseline recording. A first-time user may have no basis for an FPS estimate.
5. **Record a session.** The user arms a single selected game and launches it normally. Show Idle, Armed, Recording and Stopped with text and an icon. Provide a visible stop/discard action in the tray. Support launch timeout, exit, cancellation, interrupted capture and storage limits. Never take input focus during gameplay.
6. **Review the run.** Show average FPS, 1% low, frame-time percentiles, target and any missing samples. Show the frame-time plot and explain the most important finding before detailed counters. Keep CPU, GPU, memory, VRAM and file activity on a common clock. Mark which signals were collected on a different run.
7. **Investigate a hitch.** Select an event, examine nearby signals, distinguish coincidence from cause and suggest one controlled retest. A heavier trace is an explicit separate session. Expose uncertainty and alternative explanations.
8. **Compare and retest.** Compare captured sessions or supported candidate configurations, including upgrades. Match game version, route, resolution, settings, rendering mode and capture method where possible. Surface differences. Separate measured points from estimated ranges and withhold unsupported values. Let the player change settings in the game and measure again.

## Evidence rules

| Evidence | Example output | Guardrail |
| --- | --- | --- |
| Static | Executable references a graphics library | Does not establish that a render path ran |
| Measured | GPU busy duration and frame interval on a recorded run | Check frame caps, synchronization, sampling gaps and generated frames |
| Inferred | GPU rendering likely limits typical frames | Give the observations and a resolution-scaling retest |
| Hypothesis | A hitch coincides with file activity | Do not diagnose an SSD fault from one spike |
| Estimated | Range from comparable sessions | Show sample count, matching criteria, differences and method |
| Unavailable | No compatible trace | Keep blank values distinct from zeros |

A high allocation count alone cannot establish a leak. Look for sustained growth across repeated comparable states. Separate memory capacity and paging from bandwidth, cache and latency. Track residency and evictions when available. CPU averages can hide a single busy thread. Highlight expensive synchronization, compilation or asset loading only when evidence supports the claim. Use plain language for players and make underlying technical details available on demand.

For comparison with the designs, define average FPS as valid frame intervals divided by their total duration in seconds. The illustrated 1% low is 1000 divided by the 99th-percentile frame time in milliseconds. Keep the convention explicit in results and exports. Record sample count and duration. Separate application, displayed and generated frame measurements. Never silently mix methods.

## Minimal interference

- Idle means no permanent game watcher, no startup task and no continuous hardware sampling. The user can arm a bounded capture. Keep idle screens based on snapshots.
- No injected code, debugger attachment, game memory scraping, custom kernel driver, anti-cheat workarounds, screen recording, keyboard monitoring, forced elevation or service installation in the baseline design.
- Use supported external performance sources and filter to the selected game wherever possible. Keep buffers bounded. Disclose any system-wide data source before use. Avoid retaining unrelated process data. Record missing samples or unavailable permissions honestly.
- The mockup illustrates one-second hardware polling and a 30-minute safety stop. Treat these as suggested defaults to validate. Keep high-cost tracing separate, off by default and time-limited. Defer expensive analysis until after play.
- Default to local summaries. Raw trace retention is off. Avoid exporting full paths by default. Make deletion and discard explicit. No silent upload or automatic tuning.
- Validate impact by alternating repeated capture-off and capture-on runs over the same route. Compare average and tail frame times, hitches, CPU use, memory, disk writes and dropped samples. Document variance, scale back or stop recording if overhead is excessive, and avoid promising zero impact.

## Engineering architecture and sequencing

The main CLAUDE.md and engineering specifications are authoritative for implementation order. Build the complete backend with a headless CLI first. The proposed default stack is native C++20, MSVC/CMake, SQLite and supported Windows/NVIDIA telemetry with PresentMon. The native Qt desktop UI comes only after the mandatory backend gate. Read ARCHITECTURE.md and IMPLEMENTATION_PLAN.md for explicit contracts, build order and screen-to-service mapping.

Implement persistent data, hardware inventory, deterministic static inspection (including capability-gated optional offline Ghidra analysis), runtime capture, timeline/metrics, diagnostics, comparison, prediction, export and validation before desktop work. REA's agent workflow and AI/ML are out of scope. Use real telemetry and explicit capability limits. Do not claim unavailable counters or exact FPS from a game binary. See TESTING.md for the backend gate and overhead validation.


## Acceptance checks

- Restart and verify the preferred layout. Switch modes with search, filter and sort active. Verify keyboard operation, visible focus, long titles, missing artwork and mixed DPI.
- Add, remove and relocate a profile without mutating the game. Remove only Ludoris data. Show an actionable empty state.
- If no NVIDIA adapter, unsupported game, missing permission or unsupported counter is detected, offer the appropriate limited mode without retry loops.
- Verify that cancellation, game exit and capture failures release collectors and handles. Confirm no foreground popups, global hotkeys or continued polling.
- Test metric calculations with deterministic fixtures, duplicate events, missing data and different frame-generation modes. Show where every finding came from.
- Confirm that a first launch with no matching data makes no numerical claims. Keep the sample game figures out of the production database.

