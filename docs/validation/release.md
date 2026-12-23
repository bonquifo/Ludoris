# R1 release validation

Date: 2026-12-23. Host: Ryzen 9 9950X, RTX 5090 (driver 621.47) plus AMD integrated GPU, Windows 11 Home build 26300,
non-elevated, member of Performance Log Users.

## Package
| Item | Value |
|---|---|
| File | `out\package\Ludoris-0.1.0-win64.zip` (14.4 MB, 34 files; built locally, not committed) |
| Built from | commit `e66ed1b9ea29` (`ludoris-cli doctor` from the unpacked ZIP reports it) |
| SHA-256 | `ec9f4eb2c1a78b64d7d4f4b2d40a54ca2cacf6a8ceb66e535892af6eed628d12` |
| Signing | **Unsigned.** Windows may warn on first start |

A rebuild produces a different hash.

`tools\package.ps1` checks that the required files and notices are present, that no debug symbols or test programs are
included, that every DLL import resolves inside the package or to Windows, and that no file contains this machine's user
name or profile path.

`tools\smoke.ps1` unpacks the ZIP into a fresh temporary folder, restricts `PATH` to Windows, and passed:

- `ludoris-cli doctor`
- `ludoris.exe --smoke` (window opened, library loaded, exited)
- add the self-owned test renderer and record it: 87,602 frames
- analyse and export HTML, with no file paths in the export
- the real data folder was not created

## Tests
| Command | Result |
|---|---|
| `tools\test.ps1 -Preset x64-release -Suite all` | 869 tests, 0 failures, 6 skipped (full rerun after the failure below) |
| `tools\test.ps1 -Preset x64-debug -Suite all` | 868 tests, 0 failures, 6 skipped |
| `tools\test.ps1 -Preset x64-asan -Suite all` | 868 tests, 0 failures, 7 skipped |
| `tools\ui-lifecycle.ps1` | passed (4 runs) |
| `tools\ui-lifecycle.ps1 -CloseWhileRecording` | passed: asked first, saved the recording, exited |
| Screenshot and accessibility pass (`x64-desktop-dev`) | 21 screens rendered; every control reachable and named |
| `tools\check-placeholders.ps1`, `tools\check-publish.ps1` | OK |

Release has one test more than the other presets: `cli_e2e`, the end-to-end script (`tools\e2e.ps1`).

The 6 skips are four `EtwNoRightsRealTest` cases, which apply only to a token without capture rights, and two Tier K
cases that need an elevated terminal (they passed in an earlier elevated run, `B3-real-capture.md`). The extra
sanitizer skip is the sampler CPU budget, which instrumentation inflates.

The unit and replay suites do not cover the window code. The interface is checked by the lifecycle runs, the screenshot
pass and the smoke test.

### One failure seen, and what is known about it
In the first full Release run of the day, `CaptureGroundTruthRealTest.StoredFramesMatchTheRenderersOwnGroundTruth`
failed: 1 of 703 stored frames was 2.08 ms from the renderer's own record (limit 0.5 ms). The other frames matched with a
median of 3.5 µs, and the frame count, average FPS and both injected stalls agreed. The test then passed 10 times in a
row (worst gap 0.17 ms) with no change to code or tolerance.

The likely cause is that the renderer was interrupted between reading the clock and calling Present, while another build
was running on the machine. That is an inference; the failing run did not record thread scheduling.

## Overhead
From `overhead.md`, measured with the command-line tool on a light synthetic scene: median change -0.7 % in average FPS
and -2.5 % in 1% low, collector CPU about 0.01 logical cores, peak working set 74 MiB. The exact cost is
**inconclusive**: run-to-run variation was larger than the difference.

With the window-based app recording, `ludoris.exe` itself used 0.2 to 0.5 % of one core in most lifecycle runs and
1.4 % in one. The paired frame-rate measurement with the interface open has **not** been run.

## Deviations from the specification (MASTER_PLAN §3.3)
| Id | Deviation |
|---|---|
| D-1 | Changed by the owner: "Watch for game launches" now works (off by default) and records without arming |
| D-2 | Launchers are not followed; choose the game's own program |
| D-3 | Shader and pipeline compile stalls are always reported as unavailable |
| D-4 | No clean virtual machine test; the smoke test uses a freshly unpacked ZIP instead |
| D-5 | Custom frameless title bar matching the designs |
| D-6 | Frame-generation frames cannot be classified with PresentMon 2.6.1 |

## Not checked
- No real game has been recorded.
- No second PC, clean machine or second GPU; no build from a fresh clone.
- No paired overhead run with the interface open.
- By hand: the tray on the real taskbar, a keyboard walk, Narrator, window snapping, moving between monitors.
- Not exercised by automation: clicking the frame chart, "Locate the program", file pickers, the test-conditions and
  delete confirmations, export and delete from session history, drag and drop, and the "Start with Windows" toggle.

Further limits are listed in `docs\LIMITATIONS.md` and `backend-gate.md`.
