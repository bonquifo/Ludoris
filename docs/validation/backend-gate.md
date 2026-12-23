# G1 backend completion gate

Date: 2026-12-23. Verdict: **PASSED**, with the unvalidated items listed at the end. No UI code existed when this was run.

## Commands and results
| Command | Result |
|---|---|
| `powershell -File tools\test.ps1 -Preset x64-release -Suite all` | 843 tests, 0 failures, 6 skipped |
| `powershell -File tools\test.ps1 -Preset x64-asan -Suite all` | 842 tests, 0 failures, 7 skipped (`cli_e2e` is registered for Release only) |
| `powershell -File tools\e2e.ps1 -Preset x64-release` | passed, also run inside the Release suite as `cli_e2e` |
| `powershell -File tools\overhead.ps1 -Mode lightweight` and `-Mode long` | see `overhead.md` |
| `tools\check-placeholders.ps1`, `tools\check-publish.ps1` | OK |

The 7th ASan skip is the sensor sampler CPU budget, which instrumentation inflates. The 6 Release skips: four `EtwNoRightsRealTest` cases apply only to a token without capture rights (this one now has
them), and two Tier K cases need an elevated terminal. The two Tier K cases passed in the user's elevated run
(`B3-real-capture.md`); they were not repeated here.

Test counts by label (Release): unit 50, static 65, deep_real 6, storage 75, inventory 106, inventory_real 20,
capture 263, capture_real 28, metrics 58, diagnostics 26, external 54, prediction 24, renderer 43, renderer_real 24,
cli_e2e 1.

## Failures found while running the gate
- **`sessions analyze` never finished for a session with a warmup** (B4 code, found by the first end-to-end run). Fixed,
  with regression tests; details in `B5-comparison-prediction.md`.
- **`OwnedProcessTest.ClosingTheOwnerKillsTheWholeJob` failed once under ASan:** the process it watched was still alive
  10 s after the owner was destroyed. The test took the first process that reported the `cmd.exe` id as its parent.
  Windows reuses ids, and this host had 36 live processes with a parent id that was free, so it could have watched an
  unrelated one. That is an inference; the failing run did not record the process name. The helper now accepts only
  `ping.exe`; the process tests then passed 60 repeats under ASan. Product code was not changed.

## Machine and tools
Ryzen 9 9950X, 125.6 GiB, RTX 5090 (driver 621.47) plus AMD integrated GPU, three NVMe drives, Windows 11 Home build
26300. Non-elevated, member of Performance Log Users. MSVC 14.50, CMake 4.4.2, Windows SDK 10.0.26100, PresentMon
2.6.1 (hash-verified), Ghidra 12.2 with JDK 25 (optional). Full list: `docs\dev\ENVIRONMENT.md`.

## Requirements
| Req | Implementation | Tests | Evidence on this host | Capability states |
|---|---|---|---|---|
| S1 static inspection | `src\inspection` | static 65, deep_real 6 | Own PE fixtures and system files; real Ghidra run (`B2.md`); inspection of the renderer in E2E | Deep inspection optional and opt-in |
| H1 inventory | `src\inventory` | inventory 106, inventory_real 20 | Real snapshot: RTX 5090 mapped to NVML by PCI, AMD GPU reported `not_nvidia` (`B1-inventory.md`) | Unavailable sensors carry a status and reason |
| C1 frame capture | `src\capture\presentmon` | capture 263 and capture_real 28 (shared with C2) | Stored frames match the renderer's ground truth (`B3-real-capture.md`); 30-minute session averages 192.8 FPS against 192.9 in the renderer log | Needs Performance Log Users or elevation; otherwise `denied` |
| C2 sensors, baseline | `src\capture\sensors` | included above | NVML and Win32 samples in every real session; adapter attribution `verified` | Hard faults and per-thread CPU need the elevated trace |
| A1 metrics | `src\analysis\metrics`, `windows`, `sensors`, `services` | metrics 58, diagnostics 26, external 54 | Percentile fixtures and naive recomputation; agreement with the raw PresentMon CSV | |
| A2 diagnostics | `src\analysis\rules` | rules and service tests in diagnostics; three real runs in capture_real | GPU-bound run gives D01, CPU-bound D02, capped with stalls D11 and inconclusive D06; no bottleneck from static facts | D05 reports headroom only; D08 always unavailable |
| P1 comparison and estimates | `src\analysis\compare`, `predict`, `report` | prediction 24 | E2E: one-change comparison, `insufficient_evidence`, measured range, paired scaling with a held-out pair, reproduce (`B5-comparison-prediction.md`) | Refuses multi-component and unobserved configurations |
| DB1 storage | `src\storage` | storage 75 | Reopen, migration 1 to 2, integrity check, recovery, purge, redacted round trip into a second data folder | |
| T1 build and test | `tools\`, `tests\` | whole suite | Release and ASan builds; end-to-end script; overhead and 30-minute runs | No Qt dependency anywhere in the backend |

Real session records used above (stored in local, git-ignored data folders): E2E `b6cee75e`, `04c22198`, `71a2b9a8`,
`74672a09` (render scale 1.0); 30-minute run `a855a2ec`.

## Overhead
| Measure | Result | Goal |
|---|---|---|
| Median change in average FPS (5 pairs) | -0.7 % | loss of 2 % or less |
| Median change in 1% low | -2.5 % | loss of 5 % or less |
| Collector CPU | about 0.011 logical cores | under 0.15 |
| Peak working set | 74 MiB (77 MiB over 30 minutes) | 150 MiB or less |

Goals are met on the medians. The capture-off runs varied by 7 %, so the exact frame-rate cost is inconclusive.

## Not validated
| Item | What blocks it |
|---|---|
| Any real game, including anti-cheat or protected processes | Only the project owner runs games |
| D03, D06 with detailed evidence, and D07 on real traces; a real storage-stall diagnosis | The kernel trace needs elevation; fixtures cover the rules |
| Detailed-trace overhead | Needs elevation; without it the trace receives no events |
| Tier P CPU sample accuracy; hard-fault counts against a known value | Needs elevation |
| D04, D05, D09, D10 triggered by real data | The host never reached those conditions |
| Rule thresholds against real games | Not calibrated |
| Frame generation | The renderer cannot generate frames |
| The Windows suspend notification | Testing it means suspending the machine; the stop it triggers is tested |
| A physically full disk | The storage cap, queue overflow and free-space preflight are tested; `disk_full` handling is not |
| Reading a real third-party frame log for cross-check | None supplied yet |
