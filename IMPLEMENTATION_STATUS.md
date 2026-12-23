# Ludoris implementation status

Living record. Updated after every work package with commands run and actual results.

## Decisions (2026-12-21)
- Max 2 concurrent subagents.
- Installing dev tools, JDKs and SDKs that add value is pre-authorized.
- One elevated run allowed; all admin-only steps are consolidated in `tools/elevated-setup.ps1` (end of B3).
- Repo is public on GitHub. Commit and push per work package.
- Installer deferred until the user reviews the finished product. R1 ships a portable ZIP.
- The user tests live games personally. Claude never launches or captures a real game.
- Spec deviations D-1 to D-6 (MASTER_PLAN §3.3) presented; no objection raised.

## Phases
| Phase | Status |
|---|---|
| B0 environment and domain | **complete** 2026-12-21 (see docs/validation/B0.md) |
| B1 local state and inventory | **complete** 2026-12-22 (docs/validation/B1.md, B1-inventory.md) |
| B2 static inspection | **complete** 2026-12-22 incl. B2.8 deep adapter validated with real Ghidra 12.2 (docs/validation/B2.md) |
| B3 collection | **real PresentMon capture validated** non-elevated (docs/validation/B3-real-capture.md): frames match renderer ground truth, graceful stop 114 ms, clean ETW. Open: Tier K/P (needs an elevated run), Tier U file/disk/process providers are denied without elevation |
| B4 analysis | B4.1-B4.8 implemented and tested: metrics, hitches, sensor/window analysis, rules D01-D12, DiagnosticService/SessionService, session CLI. Real renderer captures give D01/D02/D11 as designed (docs/validation/B4-metrics.md, B4-diagnostics.md). D03/D06-detailed/D07 are fixture-only (need the elevated trace) |
| B5 comparison, prediction, export | **in progress**: B5.1-B5.7 implemented; fixtures and the end-to-end run pass (docs/validation/B5-comparison-prediction.md, B5-external-log.md). Open: B5.8 overhead and the 30-minute run |
| G1 backend gate | not started |
| U1 desktop UI | blocked until G1 |
| U2 gameplay lifecycle | blocked until G1 |
| R1 release | not started |

## Requirement matrix
| Req | Status | Evidence |
|---|---|---|
| T1 (build/test harness part) | partial | B0: Debug/Release/ASan x 50 unit tests green; scripts in tools/ |
| H1 | done | B1-inventory.md: 123 inventory tests incl. 20 on this host; RTX 5090 maps exact_pci, iGPU not_nvidia |
| DB1 (storage part) | done | B1.md: 73 storage tests in Debug/Release/ASan |
| S1 | done | B2.md: 65 static + 6 deep_real tests; real Ghidra 12.2 run; Debug/Release/ASan 318/318 |
| C1, C2 | validated for the baseline path | B3-real-capture.md; detailed Tier K/P and live-game cases still open |
| A1 (metrics part) | done on this host | B4-metrics.md, B4-diagnostics.md: frame metrics, hitches, downsample, sensor statistics, timeline, cross-check against the raw PresentMon CSV |
| A2 diagnostics | implemented; real D01/D02/D11 validated, others on fixtures | B4-diagnostics.md |
| P1 comparison/prediction | implemented; synthetic fixtures plus real renderer runs, no real game | B5-comparison-prediction.md |
| Cross-check (user addition 2026-12-22) | implemented, synthetic data only | B5-external-log.md: 43 parser + 9 cross-check tests; no real external log read yet |

## Latest verification (2026-12-22, after the first real capture)
- `x64-debug -Suite all`: 778 tests, 0 failures, 6 skipped (EtwNoRights x4 skip because the token now has the rights; TierK x2 need elevation).
- `x64-release -Suite all`: 778 tests, 0 failures, 6 skipped. `x64-asan -Suite all`: 778 tests, 0 failures, 7 skipped (the same 6 plus the sampler CPU-overhead budget, skipped only in sanitizer builds because instrumentation inflated it to 0.62 % against 0.5 %; Debug and Release enforce it).
- Real PresentMon capture of the self-owned renderer, non-elevated via Performance Log Users: matches ground truth (docs/validation/B3-real-capture.md; regression `CaptureGroundTruthRealTest`).
- Tool evaluation (FrameView SDK rejected; PresentMon console stays the frame source): docs/dev/EXTERNAL_TOOLS_EVALUATION.md.

## Latest verification (2026-12-23, after the second elevated run)
- Elevated run findings and fixes (CSwitch v5 fixed-layout fallback, totals no longer lose late events, restricted-token test skips under elevation, thread-attribution check corrected): docs/validation/B3-real-capture.md. Re-verified in a third user-run elevated run: capture_real 25/25 pass, Tier K per-thread CPU and Tier U I/O attribution confirmed on real kernel events (no further elevated run is needed for B3).
- `x64-debug -Suite all`: 781 tests, 0 failures, 6 skipped. `x64-release -Suite all`: 781 tests, 0 failures, 6 skipped. `x64-asan -Suite all`: 781 tests, 0 failures, 7 skipped.

## Latest verification (2026-12-23, after B4)
- `x64-debug -Suite all`: 811 tests, 0 failures, 6 skipped. `x64-release -Suite all`: 811 tests, 0 failures, 6 skipped. `x64-asan -Suite all`: 811 tests, 0 failures, 7 skipped. `check-placeholders` and `check-publish` OK.
- Found and fixed during B4: the external-log reader collapsed real PresentMon CSVs into one present (PresentId 0); two test-only problems (a race in the two-matching-processes test; the ground-truth test assumed every present of the renderer window reaches the screen). Details: docs/validation/B4-diagnostics.md, B5-external-log.md.

## Latest verification (2026-12-23, B5.1-B5.7)
- `x64-debug -Suite fast`: 763 tests, 0 failures, 0 skipped. `tools\e2e.ps1 -Preset x64-release`: passed (8 real renderer captures).
- Found and fixed a B4 defect: `sessions analyze` on a session with a warmup never finished and exhausted memory.
- Not yet run since these changes: `-Suite all` in Release and ASan (part of G1).

## Known limitations
See MASTER_PLAN §11.

## Commands
```
powershell -File tools\bootstrap.ps1
powershell -File tools\build.ps1 -Preset x64-release
powershell -File tools\test.ps1 -Preset x64-release -Suite fast
out\build\x64-release\bin\ludoris-cli.exe doctor
```

## Host capability state (from `ludoris-cli doctor`, 2026-12-21)
- Not elevated; not in Performance Log Users -> real PresentMon/ETW capture is **blocked** until the user runs `tools/elevated-setup.ps1` (written at the end of B3).
- RTX 5090 (driver 621.47) plus AMD iGPU present.
