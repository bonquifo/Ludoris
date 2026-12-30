# Game insight work (docs\plan\GAME_INSIGHT_PLAN.md): what was and was not checked

Written 2026-12-29. The whole plan was implemented first. The checks below were run afterwards, with the monitor off and
no game running. **No real game was inspected or recorded.**

## Checked
| Check | Result |
|---|---|
| `tools\test.ps1 -Preset x64-debug -Suite fast` | 952 tests, 0 failures, 0 skipped |
| `tools\test.ps1 -Preset x64-release -Suite all` | 1040 tests, 0 failures, 6 skipped, after the fix under "The sensor cost test" |
| `tools\test.ps1 -Preset x64-asan -Suite fast` | 952 tests, 0 failures |
| `tools\test.ps1 -Preset x64-asan -Suite all` | 1039 tests, 0 failures, 7 skipped, no sanitizer report |
| `tools\package.ps1`, then `tools\smoke.ps1` | ZIP 228.9 MB, 2769 files; smoke passed |
| `tools\e2e.ps1 -Preset x64-release` | passed (test renderer only) |
| `tools\ui-lifecycle.ps1` (plain, `-CloseWhileRecording`, `-Watch`) | passed; Ludoris was never in front and showed no window while recording |
| Screenshot harness | 29 files rendered; nine screens looked at, including "How this game works" |
| `tools\check-placeholders.ps1`, `tools\check-publish.ps1` | pass |

The skipped tests are the six that need administrator rights, or need to be without the capture rights this account has,
and in the sanitizer build also the processor cost limit.

PresentMon (2026-12-29): the latest release is still 2.6.1 and issue #758 is still open.

### The sensor cost test
It failed in two full Release runs: the Windows thread timer read 1.59 % and 1.04 % of a core (limit 0.5 %) while the
cycle counter read 0.39 % and 0.42 %. Six further runs of the same work, measured three ways:

| Measure | Range over six runs |
|---|---|
| Wall time inside the sampler's ticks | 119 to 129 ms |
| Cycle counter | 0.40 to 0.41 % of a core |
| Windows thread timer | 0.12 to 0.92 % of a core |

The thread timer charges whole 15.6 ms clock ticks, and in one run claimed 234 ms of processor time for a sampler that
had spent 121 ms working at all. The 0.5 % limit is unchanged and is now checked against the cycle counter only; the
thread timer figure is still recorded. The report also has the total time spent inside ticks, so this can be rechecked.

### One failure not repeated
In the first of those runs the integrated-graphics test read 0.53 % activity on the RTX for one second (limit 0.5 %).
Four reruns and both later full runs passed. No limit was changed.

## Faults found by testing, and fixed
- **Sensor cost.** Listing the game's threads and processor counters every second cost 10.6 % of a core. The list is now
  read every 30 seconds (sooner when unlisted threads are busy) and the slow counters every 10 seconds.
- **Screen check cost.** Every 2 seconds, all display modes were listed to find the highest refresh rate. Recording with
  the command-line tool used about 2.2 % of a core, against 0.5 % for the build of 2026-12-24 on the same workload. The
  list is now read only when the screen or resolution changes, and the figure is about 0.6 %.
- **Wrong cap verdict.** A processor-limited run with a constant workload was reported as held by a frame limit.
- **Estimates.** Direct3D 11 was listed twice; the frame cap item had no evidence; a driver value of "no cap" hid a
  disagreement between the measured pace and the game settings; counts and units read badly.

## Recording cost after the fixes
Command-line recording of the test renderer: about 0.6 % of one core after the first second. At the start of a recording
about 0.9 s of processor time is spent once (about 0.5 s before this work): thread list, settings, shader cache sizes and
screen mode. With the app, `ludoris.exe` measured 2.3 to 2.9 % over 20 seconds and 1.2 % over 90 seconds, because that window
includes the start.

## Not checked
- No real game. So none of the settings-file locations, anti-cheat skipping, Unity function names or estimates have met
  one.
- No elevated run. The detailed recording paths have never received live events.
- The paired overhead run (`tools\overhead.ps1`): it needs the monitor on. Its effect on a game's frame rate is not known.
- Growth of the spool and database over a long recording.
- Figures for frames shown on screen were taken with the monitor off and may differ with it on.
- Twenty of the rendered screens were not looked at.

## Needs an elevated terminal (not run)
`tools\elevated-probes.ps1` lists its actions and asks before doing anything. It counts the events of four Windows
trace providers, records the test renderer once with the detailed trace, and writes `insight-probes.md` here. Graphics
memory paging stays "not supported" until the DxgKrnl part of it has been looked at.

## Unverified assumptions
- Settings file locations and key names for the known-game table (Warcraft III, StarCraft II, Diablo III, Skyrim SE,
  Fallout 4).
- The NVIDIA profile setting identifiers: values were returned for the test renderer, and were not compared with the
  NVIDIA control panel.
- Signature strings used to recognize middleware and protection in program files.
- The list of library file names and their roles (`src\capture\etw\module_roles.json`).
