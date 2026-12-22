# B3 real-capture validation (non-elevated, Performance Log Users)

Date: 2026-12-22. Host: Windows 11 Home build 26300, RTX 5090 + AMD iGPU. The user ran `tools\elevated-setup.ps1` once; it
added the account to Performance Log Users and then aborted (script bug, since fixed) before its elevated tests. After a
reboot the normal, non-elevated token contains `BUILTIN\Performance Log Users`. Everything below ran non-elevated.

## What was validated for real
Target: the self-owned `ludoris-test-renderer.exe` (never a game), 60 fps cap, `--gpu-load 20000`, `--ground-truth` CSV.
Capture: `ludoris-cli capture start --attach-pid <renderer> --limit-seconds 20`, data dir under `.data\` (never the real
data root).

| Check | Result |
|---|---|
| `capture start` full path (arm, record, stop, finalize) | exit 0, session `completed`, completeness `complete` |
| PresentMon 2.6.1 launched non-elevated under the group right | works; header equals the documented default header |
| Raw output sanity (6 s manual run of the pinned binary) | 356 rows for 6 s, about 16.5 ms intervals |
| Stored frames vs renderer ground truth | 1133 stored `app_present` frames, 1132 ground-truth frames in the same QPC window; **all 1133 matched** a ground-truth frame within 33 us of present start (median 3.5 us) |
| Frame time agreement | median 16.613 ms stored vs 16.614 ms truth; average FPS 56.659 vs 56.654 |
| A genuine 1146 ms renderer stall mid-capture | stored 1146.075 ms vs truth 1146.076 ms; the catch-up interval 0.194 vs 0.197 ms. Kept, never filtered |
| Graceful stop | `provider_stopped` kind `graceful`, `shutdown_latency_ms` 114, helper exit code 0, `forced_stop` false |
| Cleanup | no `Ludoris-*` ETW session left, no helper process left |
| Operations row | `etw_session:Ludoris-PM-<id>` recorded and marked `succeeded` |
| Sensors in the same session | 734 sensor rows |
| PresentMon `PresentMonRightsTest.*` (4 tests, previously skipped) | pass |

## Automated regression for the above
`tests\capture\capture_ground_truth_real_test.cpp` (`CaptureGroundTruthRealTest.StoredFramesMatchTheRenderersOwnGroundTruth`,
label `capture_real`): CaptureService with the system deps captures the self-owned renderer for 12 s (60 fps cap, injected
hitches 100/250/400 ms) and compares the stored session with the renderer's ground truth. Three consecutive runs: stored
`app_present` count equals the ground-truth count in the window (699, 706, 706); present-start match median 2.5-3 us, worst
218 us; median frame time within 0.01 ms; hitch durations within 0.3 ms (100.28/100.195/100.145 vs 100.28/100.194/100.142 ms;
250.135/250.133/250.139 vs 250.133/250.131/250.137 ms); graceful stop 79-111 ms; no ETW session, helper process or staging left.
It skips without tracing rights or an NVIDIA adapter. The real tests now depend on the renderer target in CMake.

A flaky test was adjusted: `PresentMonRightsTest.ForcedStopFallbackLeavesNoSession` stops the helper a few milliseconds after
start; about one run in ten PresentMon had not finished starting and exited non-zero once its trace session was stopped, which
the adapter honestly reports as `provider_failed`. The test now accepts that outcome and still asserts clean-up.

## Defects found and fixed
1. **PresentId is 0 on every row.** In real 2.6.1 output with `--write_display_metadata` the `PresentId` column is always 0
   (DXGI flip model, composed). The normalizer used it to collapse display instances, so the whole capture collapsed into
   one present (`app_frame` and `app_present` had 1 frame each, `displayed` was correct). Fix: a present is identified by
   `(PresentId, TimeInQPC)`; a zero id no longer becomes the provider sequence. Regression tests:
   `AZeroPresentIdOnEveryRowDoesNotMergeDistinctPresents`, `DisplayInstancesOfOnePresentStillCollapseWhenThePresentIdIsZero`.
   Assumption (not verifiable here): all display instances of one present share the same `TimeInQPC`. It needs a frame-
   generation or multi-instance workload to confirm; the user's live-game runs can show it.
2. `tools\elevated-setup.ps1` aborted on native stderr under `$ErrorActionPreference = 'Stop'` (Windows PowerShell 5.1).
   Native exit codes are now checked explicitly.

## Plan assumption refuted: Tier U needs more than the group
`docs/plan/MASTER_PLAN.md` 3.4c guessed that Performance Log Users is enough for the manifest providers. Probed result:
`StartTraceW` succeeds, but `EnableTraceEx2` for `Microsoft-Windows-Kernel-File`, `-Disk` and `-Process` fails with
`ERROR_ACCESS_DENIED` (5); only `Microsoft-Windows-Kernel-Memory` is accepted. So without elevation the detailed trace
cannot attribute file or disk I/O or build the thread-to-process map. The provider degrades as designed: the file and disk
families become explicit non-ok samples with a reason (no zeros), nothing from other processes appears, no session is left.
Test `EtwRightsRealTest.TierUAttributesKnownFileIoToTheTargetOnly` now verifies that degradation when the file provider is
denied, and the original byte-accuracy assertions when it is enabled.

## Still not validated
- Tier K (kernel scheduler, hard faults, file/disk I/O) and Tier P: need an elevated run (`EtwRightsRealTest.TierK*` skip).
  This is also the only way file/disk I/O attribution can work at all on this host.
- Frame-generation / multi-instance presents, anti-cheat / protected-process denied path, multi-adapter edge cases
  (user's live-game tests).
- Whether a non-zero `MsBetweenSimulationStart` marks a game that emits Reflex / PC Latency markers.

## Environment note
`nvfvsdksvc_x64.exe` (NVIDIA's FrameView SDK service, part of the installed NVIDIA software) was already running a
`PresentMon_x64.exe` child in session 0 on this host. It is not ours and was never touched; Ludoris's own named sessions
coexisted with it without a problem.
