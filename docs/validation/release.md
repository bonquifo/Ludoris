# R1 release validation

Date: 2026-12-23. Host: Ryzen 9 9950X, RTX 5090 (driver 621.47) plus AMD integrated GPU, Windows 11 Home build 26300,
non-elevated, member of Performance Log Users.

## Package
| Item | Value |
|---|---|
| File | `out\package\Ludoris-0.1.0-win64.zip` (14.4 MB, 34 files; built locally, not committed) |
| Built from | commit `7b274274b33d` (`ludoris-cli doctor` from the unpacked ZIP reports it) |
| SHA-256 | `1848f644b28545b0780e75482ed1f3e0600ba98148955aac64f0c99fcbdcbf14` |
| Signing | **Unsigned.** Windows may warn on first start |

A rebuild produces a different hash.

`tools\package.ps1` checks that the required files and notices are present, that no debug symbols or test programs are
included, that every DLL import resolves inside the package or to Windows, and that no file contains this machine's user
name or profile path.

`tools\smoke.ps1` unpacks the ZIP into a fresh temporary folder, restricts `PATH` to Windows, and passed:

- `ludoris-cli doctor`
- `ludoris.exe --smoke` (window opened, library loaded, exited)
- add the self-owned test renderer and record it: 77,650 timing samples stored (about 25,900 frames)
- analyse and export HTML, with no file paths in the export
- the real data folder was not created

The package built before the readout was also run with watching on and `--background`, as a sign-in start does: no window appeared, the
test renderer was recorded without arming (about 1,770 frames, printed as 5,320, ended with the renderer), and a second start brought the running
window forward. That was a one-off script, not part of the smoke test.

**Frame counts before the readout work were about three times too high.** The stored "frames received" counted timing
samples, one per series for each frame. The capture screen showed that number, and the lost-frame share used by the
background-load finding and by estimates was about a third of its true value. It now counts frames. Recordings made with
the earlier package keep the old number.

## Tests
| Command | Result |
|---|---|
| `tools\test.ps1 -Preset x64-release -Suite all` | 889 tests, 0 failures, 6 skipped |
| `tools\test.ps1 -Preset x64-debug -Suite all` | 888 tests, 0 failures, 6 skipped |
| `tools\test.ps1 -Preset x64-asan -Suite all` | 888 tests, 0 failures, 7 skipped |
| `tools\ui-lifecycle.ps1 -Overlay`, `-Watch -Overlay` | passed: the in-game readout was click-through, never focused, inside the game window |
| `tools\ui-lifecycle.ps1 -Watch` | passed: recorded by itself, ended with the renderer, no window |
| `tools\ui-lifecycle.ps1` | passed |
| `tools\ui-lifecycle.ps1 -CloseWhileRecording` | passed: asked first, saved the recording, exited |
| Screenshot and accessibility pass (`x64-desktop-dev`) | 23 images rendered (two of the readout); every control reachable and named |
| `tools\check-placeholders.ps1`, `tools\check-publish.ps1` | OK |

Release has one test more than the other presets: `cli_e2e`, the end-to-end script (`tools\e2e.ps1`).

The 6 skips are four `EtwNoRightsRealTest` cases, which apply only to a token without capture rights, and two Tier K
cases that need an elevated terminal (they passed in an earlier elevated run, `B3-real-capture.md`). The extra
sanitizer skip is the sampler CPU budget, which instrumentation inflates.

The unit and replay suites do not cover the window code. The interface is checked by the lifecycle runs, the screenshot
pass and the smoke test.

### Failures seen in the real-capture ground-truth test
`CaptureGroundTruthRealTest.StoredFramesMatchTheRenderersOwnGroundTruth` failed twice on 2026-12-23, in two different
ways. Code and tolerances were not changed to make it pass.

1. **Release, one timing gap.** 1 of 703 stored frames was 2.08 ms from the renderer's record (limit 0.5 ms). Everything
   else agreed. It then passed 10 times in a row (worst gap 0.17 ms). Another build was running at the time; an
   interrupted renderer is the likely cause, but that is an inference.
2. **ASan, frames not shown.** 494 of 674 presents never reached the screen (every other observed run showed all of
   them). The `app_frame` series had all 700 frames the renderer drew, but `app_present` had 674, so its average was
   54.3 FPS against a true 58.3. **The cause is not known.** It did not recur in 10 repeats, or when the renderer was
   minimised, hidden, or run far above the refresh rate (3,854 unshown frames, one without the value).

What the second one means for a user: reports take `app_frame` first, so the headline figures would have been right. A
figure computed from `app_present` can be wrong when PresentMon leaves that value out. The test now keeps PresentMon's
raw rows when it fails.

## Overhead
From `overhead.md`, measured with the command-line tool on a light synthetic scene: median change -0.7 % in average FPS
and -2.5 % in 1% low, collector CPU about 0.01 logical cores, peak working set 74 MiB. The exact cost is
**inconclusive**: run-to-run variation was larger than the difference.

With the window-based app recording, `ludoris.exe` itself used 0.2 to 0.5 % of one core in most lifecycle runs and
1.4 % in one. While only watching for games it used 0.62 % (one 20 s sample). The paired frame-rate measurement with the interface open has **not** been run.

With the in-game readout shown, `ludoris.exe` used 0.8 to 1.8 % of one core while recording. Its effect on how the
full-screen test renderer was presented is in `ui-validation.md`.

## Deviations from the specification (MASTER_PLAN §3.3)
| Id | Deviation |
|---|---|
| D-1 | Changed by the owner: "Watch for game launches" now works (off by default) and records without arming |
| D-2 | Launchers are not followed; choose the game's own program |
| D-3 | Shader and pipeline compile stalls are always reported as unavailable |
| D-4 | No clean virtual machine test; the smoke test uses a freshly unpacked ZIP instead |
| D-5 | Custom frameless title bar matching the designs |
| D-6 | Frame-generation frames cannot be classified with PresentMon 2.6.1 |
| D-7 | Added at the owner's request: an optional in-game readout, off by default |

## Not checked
- No real game has been recorded, and automatic recording and the readout have only seen the test renderer.
- An actual sign-in start with Windows, and recording a game that had been updated through the interface.
- No second PC, clean machine or second GPU; no build from a fresh clone.
- No paired overhead run with the interface open.
- By hand: the tray on the real taskbar, a keyboard walk, Narrator, window snapping, moving between monitors.
- Not exercised by automation: clicking the frame chart, "Locate the program", file pickers, the test-conditions and
  delete confirmations, export and delete from session history, drag and drop, and the "Start with Windows" toggle.

Further limits are listed in `docs\LIMITATIONS.md` and `backend-gate.md`.
