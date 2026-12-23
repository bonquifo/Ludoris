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

## Second elevated run (user-run, one-time): what it found
Elevated, `capture_real` ran 25 tests with 3 failures; an elevated detailed capture of the renderer exited 0 (3627 frames,
14150 sensor samples, `eventsLost 0`; Tier K, Tier P and Tier U all started; no leftover ETW sessions; Tier K and Tier U
file-byte cross-check totals were equal, 56126). The three failures were real defects or test artifacts, not rights problems:

1. **Classic CSwitch (opcode 36, version 5) has no TDH schema on this build.** `TdhGetEventInformation` returns 1168
   (`ERROR_NOT_FOUND`), so no context switch was ever decoded: per-thread CPU time was 0, ready time grew until the end,
   no per-bin rows. Fix: when TDH reports `ERROR_NOT_FOUND` for the classic CSwitch the decoder uses the documented 24-byte
   fixed layout (NewThreadId @0, OldThreadId @4, OldThreadState @14), only if the payload is at least 24 bytes and the
   state is plausible (<= 8). The fallback stays visible in the stop report `schemaProblems`. Unit tests use a SYNTHETIC
   v5 record; whether the real payload matches the documented layout is checked only by the elevated test
   `EtwRightsRealTest.TierKMeasuresPerThreadCpuOfABusyWorker`, which has not been re-run since.
2. **Late events were dropped from the cumulative totals.** Kernel I/O arrives through a different session than the CPU
   events and can reach the aggregator after its bin was finalized (reorder slack 500 ms; `eventsLate` was 594). Such events
   lost their totals as well as their bin row, so per-process `disk_read_bytes` was 0 while the cross-check showed
   67108864 bytes. Totals (bytes, ops, faults, waits, CPU and ready spans) are now added before the bin lookup and spans
   are not clipped for the totals; a late event only loses its time-series row and is still counted in `eventsLate`.
   Regression test: `EtwAggregatorTest.LateIoAndSpansStillCountInTheCumulativeTotals`.
3. `PresentMonRightsTest.RestrictedTokenWithoutTheTracingGroupsIsRightsDenied`: a restricted token derived from an elevated
   token cannot start a console child (0xC0000142). Test artifact; the test now skips under elevation (Ludoris never
   runs elevated).

The ~40 "tid is not a thread of this process" assertions came from the test, not the product: it only compared against
snapshots taken before and during the run, so threads started and ended in between (thread-pool and ETW consumer threads)
were unknown. The check is now: an unknown tid must not belong to another live process (the count of ended ones is printed).

## Third elevated run (user-run): the fixes hold
`capture_real` elevated: 25 tests, 0 failures (the restricted-token test skipped by design); elevated detailed capture of the
renderer exit 0 (3669 frames, 17800 sensor samples, 3 streams, `lostEvents 0`, `realTimeBuffersLost 0`, no leftover sessions).
- `EtwRightsRealTest.TierKMeasuresPerThreadCpuOfABusyWorker` PASSES against real kernel events, so the documented CSwitch
  fixed layout matches this build's real v5 payload. The stop report still lists `Thread CSwitch v5: TdhGetEventInformation
  returned 1168` in `schemaProblems`, as intended (the fallback is visible).
- `EtwRightsRealTest.TierUAttributesKnownFileIoToTheTargetOnly` PASSES: per-process file and disk bytes of the known I/O are
  within tolerance; no thread entity of another live process; 0 ended-thread entities outside the snapshots.
- Observations, not failures: `eventsLate` is still 1100-1600 in a file-I/O-heavy run (now harmless for totals);
  `cpuStateMismatches` about 150 per run (the trace starts mid-run, so a CPU's first switch-out names a thread the aggregator
  did not see running); `ioFromManifest.disk*` is 0 while `ioFromKernel.disk*` carries the bytes (manifest disk events are not
  attributable to a file object here, so Tier K is the disk source).

## Still not validated
- Tier P (PROFILE sampling) accuracy beyond "started and delivered samples"; hard-fault counts (the fresh mapped-file test saw
  soft faults only, so it asserts nothing about hard faults).
- Frame-generation / multi-instance presents, anti-cheat / protected-process denied path, multi-adapter edge cases
  (user's live-game tests).
- Whether a non-zero `MsBetweenSimulationStart` marks a game that emits Reflex / PC Latency markers.

## Environment note
`nvfvsdksvc_x64.exe` (NVIDIA's FrameView SDK service, part of the installed NVIDIA software) was already running a
`PresentMon_x64.exe` child in session 0 on this host. It is not ours and was never touched; Ludoris's own named sessions
coexisted with it without a problem.
