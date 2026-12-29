# Game insight work (docs\plan\GAME_INSIGHT_PLAN.md): what was and was not checked

Written 2026-12-29. The user asked for the whole plan to be implemented before anything is tested.

## Checked
- The code and the new tests compile (`tools\build.ps1 -Preset x64-debug` and `x64-release-desktop`).
- `tools\check-placeholders.ps1` and `tools\check-publish.ps1` pass.
- PresentMon (2026-12-29): the latest release is still 2.6.1 and issue #758 is still open, so there is nothing to adopt.

## Not checked
- No test has been run, old or new. Some older tests expect the previous rule set and reports.
- Neither the app nor the command line has been started, so no screen has been looked at.
- No real game, and no elevated run. The detailed (elevated) recording paths have never received live events.
- Capture overhead with thread sampling, and the growth of the spool and database, have not been measured.
- The package, smoke test, end-to-end script and window lifecycle script have not been run.

## Needs an elevated terminal (not run)
`tools\elevated-probes.ps1` lists its actions and asks before doing anything. It counts the events of four Windows
trace providers, records the test renderer once with the detailed trace, and writes `insight-probes.md` here. Graphics
memory paging stays "not supported" until the DxgKrnl part of it has been looked at.

## Unverified assumptions
- Settings file locations and key names for the known-game table (Warcraft III, StarCraft II, Diablo III, Skyrim SE,
  Fallout 4).
- The NVIDIA profile setting identifiers read for the frame limit, VSync, low latency and power mode.
- Signature strings used to recognize middleware and protection in program files.
- The list of library file names and their roles (`src\capture\etw\module_roles.json`).
