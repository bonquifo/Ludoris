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
- 2026-12-23: the user asked for recording to start with the game, like the NVIDIA overlay. "Watch for game launches"
  works (off by default), replacing D-1.
- 2026-12-23: the user asked for an optional in-game overlay with minimal information. Added as deviation D-7 (off by
  default, separate click-through window, no injection). Checks and the presentation measurement are in
  docs/validation/ui-validation.md.
- 2026-12-23: fixed while checking it: "frames received" counted timing samples (about three per frame), which also
  understated the lost-frame share. It now counts frames.
- 2026-12-23: the user asked for REA, included in the main download, to read a game's code structure (deviation D-8), and
  decided against any AI model: Ludoris writes the explanations. **Planned, not started:** docs/plan/GAME_ANALYSIS_PLAN.md.
- 2026-12-27: the user decided Ludoris must not read the running game's memory, even read-only.
- 2026-12-28: the user asked for outside-in estimates of how every game works, and approved deviations D-11 (game
  settings files) and D-12 (D08 from the driver shader cache), thread sampling with the lowest query right (skipped for
  anti-cheat games) and a read-only NVIDIA profile read. Implemented 2026-12-29 (see "Current work" below).
- 2026-12-29: after the first real recording the user asked for the two faults it showed to be fixed, and for Ludoris to
  find a game's settings file when the game is first launched and remember it (this widens D-11 from "known places and
  my choice": folders named after the game are searched; only recognized keys are kept). Done the same night (schema 4):
  `test.ps1 -Preset x64-release -Suite all` 1046, 0 failures, 6 skipped; `x64-asan -Suite all` 1045, 0 failures, 7
  skipped; `package.ps1`, `smoke.ps1`, `check-placeholders.ps1`, `check-publish.ps1` passed. D10 now compares busy
  stretches only and reports a power limit alone as information; impossible GPU engine readings are stored as invalid.
- 2026-12-30: the user decided a recording lasts from game launch to game close. `capture.record_limit_s` defaults to 0
  (no limit; 1 to 120 minutes can still be chosen) and the spool cap to 2 GiB. Detailed traces keep their own limit.
  `test.ps1 -Preset x64-release -Suite all` 1048, 0 failures, 6 skipped; `e2e.ps1`, `ui-lifecycle.ps1` (three modes),
  `package.ps1`, `smoke.ps1` and both source checks passed. The sanitizer suite was not rerun for this change.
- 2026-12-30: the user asked for official titles and launchers, one page per game, recent sessions of all games, an
  anti-cheat check before analysis, a 3D drawing of the PC with a recording's flow on it, and a game analysis over all
  recordings; approved deviations D-13 to D-16, the D-7 amendment and the D-11 extension (MASTER_PLAN §3.3).
  Implemented the same day (see "Current work" below).

## Phases
| Phase | Status |
|---|---|
| B0 environment and domain | **complete** 2026-12-21 (see docs/validation/B0.md) |
| B1 local state and inventory | **complete** 2026-12-22 (docs/validation/B1.md, B1-inventory.md) |
| B2 static inspection | **complete** 2026-12-22 incl. B2.8 deep adapter validated with real Ghidra 12.2 (docs/validation/B2.md) |
| B3 collection | **complete** 2026-12-23: real PresentMon capture validated non-elevated; Tier K per-thread CPU and Tier U I/O attribution confirmed in a user-run elevated run (docs/validation/B3-real-capture.md). Tier P accuracy unvalidated |
| B4 analysis | **complete**: metrics, hitches, sensor/window analysis, rules D01-D12, services and CLI. Real renderer captures give D01/D02/D11 as designed; D03/D06-detailed/D07 are checked on fixtures only (docs/validation/B4-metrics.md, B4-diagnostics.md) |
| B5 comparison, prediction, export | **complete** 2026-12-23 (docs/validation/B5-comparison-prediction.md, B5-external-log.md, overhead.md) |
| G1 backend gate | **G1 = PASSED** 2026-12-23 (docs/validation/backend-gate.md; unvalidated items listed there) |
| U1 desktop UI | **complete** 2026-12-23: all screens 01-20 of the catalogue, tray and close behaviour (docs/validation/ui-validation.md; items not exercised by automation listed there) |
| U2 gameplay lifecycle | **complete except** the paired overhead run with the interface (needs the display on) and hands-on checks of the real tray, keyboard and Narrator (ui-validation.md) |
| R1 release | **complete** 2026-12-23: portable ZIP, package and smoke checks (docs/validation/release.md). Unsigned; no clean-machine test; installer deferred by decision |

## Requirement matrix
| Req | Status | Evidence |
|---|---|---|
| T1 (build, tests, E2E, overhead) | done | backend-gate.md: Release and ASan suites, end-to-end script, overhead and 30-minute runs |
| H1 | done | B1-inventory.md: 123 inventory tests incl. 20 on this host; RTX 5090 maps exact_pci, iGPU not_nvidia |
| DB1 (storage part) | done | B1.md: 73 storage tests in Debug/Release/ASan |
| S1 | done | B2.md: 65 static + 6 deep_real tests; real Ghidra 12.2 run; Debug/Release/ASan 318/318 |
| C1, C2 | validated for the baseline path on the test renderer | B3-real-capture.md; no live game yet |
| A1 (metrics part) | done on this host | B4-metrics.md, B4-diagnostics.md: frame metrics, hitches, downsample, sensor statistics, timeline, cross-check against the raw PresentMon CSV |
| A2 diagnostics | implemented; real D01/D02/D11 validated, others on fixtures | B4-diagnostics.md |
| P1 comparison/prediction | implemented; synthetic fixtures plus real renderer runs, no real game | B5-comparison-prediction.md |
| Cross-check (user addition 2026-12-22) | implemented, synthetic data only | B5-external-log.md: 43 parser + 9 cross-check tests; no real external log read yet |

## Latest verification (2026-12-23, watch for game launches)
- Added "Watch for game launches" (off by default), one instance per data folder, hidden sign-in start. Fixed: Preferences on/off settings were never saved; an updated game could not be recorded again.
- With the in-game readout (2026-12-23): `x64-release -Suite all`: 889 tests, 0 failures, 6 skipped. `x64-debug`: 888, 0, 6. `x64-asan`: 888, 0, 7.
- An earlier ASan run failed the ground-truth capture test with most frames not shown on screen; cause unknown, see docs/validation/release.md.
- `tools\ui-lifecycle.ps1 -Watch` passed; the packaged app recorded the test renderer from a hidden start. ZIP rebuilt from `6151cd9`, smoke test passed.

## Latest verification (2026-12-23, release)
- `x64-release -Suite all`: 869 tests, 0 failures, 6 skipped. `x64-debug -Suite all`: 868 tests, 0 failures, 6 skipped. `x64-asan -Suite all`: 868 tests, 0 failures, 7 skipped.
- One transient failure in an earlier Release run (ground-truth frame match, 1 of 703 frames), then 10 passes in a row; details in docs/validation/release.md.
- `tools\package.ps1` and `tools\smoke.ps1` passed on commit `e66ed1b`; `tools\ui-lifecycle.ps1` (both modes) passed.
- Added: the report's frame chart opens the timeline; a moved game can be relocated from its drawer.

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

## Latest verification (2026-12-23, G1)
- `x64-release -Suite all`: 843 tests, 0 failures, 6 skipped. `x64-asan -Suite all`: 842 tests, 0 failures, 7 skipped.
- `tools\e2e.ps1` passed. Overhead: medians within goals, exact cost inconclusive; 30-minute capture bounded (overhead.md).
- Found and fixed: `sessions analyze` on a session with a warmup never finished (B4 defect); a process-cleanup test could watch an unrelated process.

## Current work: docs/plan/GAME_SUMMARY_PLAN.md
Implemented 2026-12-31 (the user reviewed the plan and asked for it end to end). **No real game has been inspected or
recorded.** Results are from synthetic data and the test renderer; details and limits in
[game-summary.md](docs/validation/game-summary.md).

| Work package | Status |
|---|---|
| WP1 limit of each stretch, WP2 performance model | done: fast 1069/1069; CLI `sessions model` |
| WP3 goal and steadiness, WP4 bottlenecks and part states, WP5 temperature and power | done: synthetic tests for each label, goal source and grade |
| WP6 rating checks | done: snapshots now keep the card's default power limit, its BAR1 size and each module's bank |
| WP7 processor table | done: `data/processors.csv`, `tools/hardware-table/update.ps1`, in the package. Rebuilt 2027-01-01 from the user's specification workbook (3,244 processors, no network) in place of Wikipedia pages |
| WP8 summary on the game page, diagram states, My hardware, CLI | done: seen in the screenshot harness on a test-renderer recording |
| WP9 documents | done |

Final checks: release `all` 1189, 0 failures, 6 skipped; ASan `fast` 1101, 0 failures; `summary-real.ps1` (4 cases),
`package.ps1`, `smoke.ps1`, `check-placeholders.ps1`, `check-publish.ps1` passed. Installed over the user's copy
2027-01-01, at their request.

Fixed 2027-01-01, found while checking a recording with the user: "What holds it back" now says in how many
recordings each finding was seen, and "How sure" calls the processor side a range only when a range is shown.
`build.ps1 -Preset x64-release` and `test.ps1 -Preset x64-release -Suite fast`: 1104 tests, 0 failures. `package.ps1`
and `smoke.ps1` passed; installed over the user's copy the same day, at their request.

2027-01-02, asked for by the user: a **stall rate** (time in stalled frames over recorded time) on the game page, the
report and the CLI; and **freezes when switching tabs** on a game page fixed. Causes: the window's thread waited on the
one database lock while the system flow (18 to 21 s for a long game) and other slow screens loaded; the overview was
rebuilt on every visit, queueing those loads again; a replaced flow panel could be written to by its late load; and
opening a game page built every library card to show one. Now slow screens read through their own connections, a new
recording is analysed without holding the window's lock, unchanged pages are kept, and built flows are remembered.
Measured with a temporary harness over a copy of the user's data (deleted afterwards), clicking the tabs for 30 s: old
code unresponsive 15 s in total, up to 6 s at once; new code 0 s, each switch 0 to 6 ms; opening the page 174 to 63 ms.
The first build of a long game's system flow still takes about 20 s, in the background.

## Previous work: docs/plan/GAME_PAGE_PLAN.md
Started 2026-12-30 (implementing session; the user away, asked for it end to end). **No real game has been inspected or
recorded.** Results are from synthetic data and the test renderer.

| Work package | Status |
|---|---|
| WP1 official title, launcher, cover art | done 2026-12-30: `test.ps1 -Preset x64-debug -Suite fast` 974/974; CLI checked with a synthetic Steam library |
| WP2 anti-cheat check and careful mode | done 2026-12-30: fast 982/982; `x64-desktop-dev` builds; no real anti-cheat seen (lists written in the tests) |
| WP3 hardware facts for the drawing | done 2026-12-30: inventory 108, application 85, storage 77, capture 287 pass; CPU package power found without admin and now recorded ([game-page.md](docs/validation/game-page.md)) |
| WP4 flow of a recording | done 2026-12-30: application tests 90/90 (GPU-bound, CPU-bound, finding and time windows, slowest moments, no NVML); CLI `sessions flow` checked on a test-renderer recording |
| WP5 game analysis across recordings | done 2026-12-30: fast 1007/1007; synthetic multi-recording tests (time-weighted average, pooled percentiles, setup splits, finding statuses, strengths and suppression, left out/imported/detailed); CLI `games analysis`, `games flow`, `sessions include` |
| WP6 Unity and Unreal | done 2026-12-30: fast 1030/1030; facts from game files, engine thread roles, stutter patterns, PC Latency and cross-adapter columns, engine logs after the game closes (synthetic logs only; CLI `games engine`) |
| WP7 game page and recent sessions | done 2026-12-30: `recent_test.cpp` (order, paging, filters, removed game) with application tests 99/99; `x64-desktop-dev` builds; screenshot harness shows the game page tabs, recent sessions, the launcher line on cards and rows, with no accessibility finding; lifecycle modes run with WP10 |
| WP8 3D PC model | done 2026-12-30: fast 1047/1047 (pc3d 12: layout, laptop, caps, missing data, picking from three angles, camera limits); screenshot harness on this PC and four example machines at 150 % and 100 %, no accessibility finding, 10 parts exposed to screen readers; frame on the integrated GPU 1.50 ms including read-back (target 4 ms) |
| WP9 system flow view | done 2026-12-30: harness shows one recording, all recordings, power, animations off, and CPU-bound, storage-stall and no-NVML cases; `ui-lifecycle.ps1` in all three modes passed; moving pulses cost about 1 to 1.5 % of one core at 15 frames a second (the plan asks for under 1 %) |
| WP10 checks, documents, hand-over | done 2026-12-30: release `all` 1135, 0 failures, 6 skipped; ASan `all` 1134, 0 failures, 7 skipped; `e2e.ps1 -Seconds 130`, `ui-lifecycle.ps1` (3 modes), `overhead.ps1`, `package.ps1`, `smoke.ps1` and both checks passed; user data backed up, build installed but **not started** (its first start re-reads the games' files, which the user is asked about first); database upgrade tried on a copy (`maintenance check` ok) |
| Fixes after the first live recording | done 2026-12-30: the system flow read the game's video memory from another adapter's counter (shown as 0, and averaged into the all-recordings figure); it now takes the counter of the recording's adapter. A setup name said "settings not stated" without saying that only some recordings state none; it now says how many. `test.ps1 -Preset x64-debug -Suite fast` 1049/1049; `x64-release-desktop`, `package.ps1`, `smoke.ps1` passed |

The user started the installed build on 2026-12-30: the database upgrade to schema 6 is in its log, and a recording followed.
DLSS "Ultra Quality" (2026-12-30, asked for by the user): it is now an upscaler mode of its own (`dlss_ultra_quality`), so
a change from it starts a new setup. Schema 7 (`migration_0007.cpp`) fills it in for earlier recordings from the settings
they stored; an upscaler the player entered is left alone. Setup names and "What changed" show the mode's name. Fast
suite 1050/1050. A recording that stored no settings still joins whichever setup is newest; it can be left out on its page.

Differs from the plan:
- WP1: add and relocate call identification through `application/game_identity`, not inside `ProfileService` (storage
  cannot depend on inspection).
- WP1: Steam's cover cache is found through the "Steam" entry of the installed-programs list and the game's own library,
  not only the library holding the game (secondary libraries have no cache).
- WP2: anti_cheat_rules.json holds no install files; each product names its inspection rule instead, so a file name is written once.
- WP2: Denuvo Anti-Cheat is not listed (only third-party pages name its files).
- WP2: a game last inspected with the shorter list counts as unknown (careful) until it is checked again, which the
  app does by itself at start and before watching records it.
- WP5: the pooled flow adds up the recordings' one-second sensor readings (not the five-second analysis windows), and a
  change of Windows build or of collector details does not start a new setup.
- WP6: engine names, thread tables and facts are in code, not in `engine_rules.json`; only the log patterns are a data
  file (`engine_log_rules.json`). Threads are numbered by creation time so that thread 1 is the main thread.
- WP6: the new frame columns are in migration 0006, not 0005. `--track_app_timing` and `--track_frame_type` are not
  used (they need Intel's instrumentation in the game).
- WP7: the Overview without recordings links to the estimate rather than repeating it, and a removed game's page (opened from recent sessions) hides Record, Before you play and the menu.
- WP6: overhead of the two PresentMon options is not measured separately (they add columns only); `overhead.ps1` runs
  with them on in WP10.
- WP9: the animation runs at 15 frames a second and costs about 1 to 1.5 % of one core while the drawing is in view and
  Ludoris's window is in front; the plan's limit is 1 %. The cost is in Qt and the graphics driver presenting the window
  ([game-page.md](docs/validation/game-page.md)).
- WP7, WP8 and WP9 are one commit: the game page, the drawing and the flow view share files.
- WP8, WP9: how busy a part was is a bar under its label, not a ring or fill on the part itself; graphics built into the
  processor are labelled only when pointed at.
- WP3: the card's PCIe label shows the measured lane count and "when busy" when an idle card runs a lower generation.

## Earlier work: docs/plan/GAME_INSIGHT_PLAN.md
Planned 2026-12-28, implemented 2026-12-29, then checked the same day with the monitor off and no game running.
Ludoris learns from outside and never reads the running game's memory; the user's answers were all yes (game settings
files, D-11; thread names and CPU time with the lowest query right, skipped for anti-cheat games; shader cache evidence
for D08, D-12; NVIDIA profile read-only). **No real game has been inspected or recorded.**

| Work package | Status |
|---|---|
| WP1 frames shown, D13, any-rate cap check, display mode, recording limit | implemented; tests and test renderer |
| WP2 threads, extra counters, shader cache growth, D14 | implemented; tests and test renderer; cost measured |
| WP3 signature scan, encrypted-code detection | implemented; tests |
| WP4 settings snapshots (game, Windows, NVIDIA) | implemented; tests; no real game's settings file |
| WP5 detailed recordings, D15, function names | implemented; tests only; needs the user's elevated probe run |
| WP6 estimates and the "How this game works" page | implemented; tests; screen looked at with test renderer data |
| WP7 guided experiments | implemented; tests |
| WP8 documents, package, release check | done except the paired overhead run (needs the monitor on) |

Commands run (2026-12-29), details in docs/validation/game-insight.md:
`test.ps1 -Preset x64-debug -Suite fast` 952/952; `x64-release -Suite all` 1040, 0 failures, 6 skipped (the sensor cost
test now checks its 0.5 % limit on the cycle counter, not the 15.6 ms thread timer); `x64-asan -Suite all` 1039, 0 failures, 7 skipped; `package.ps1`, `smoke.ps1`, `e2e.ps1`,
`ui-lifecycle.ps1` (three modes), the screenshot harness, `check-placeholders.ps1` and `check-publish.ps1` passed.
Found and fixed: sensor cost 10.6 % of a core; screen check cost that put recording at 2.2 % (now about 0.6 %); a
constant workload reported as a frame cap; four faults in the wording and evidence of the estimates.

Differs from the plan:
- "Why?" lists what an item rests on as text; it does not jump to the timeline or the inspection row.
- One new screenshot shot (21-how-it-works); none for a protected-code or a no-recordings profile.
- Graphics memory paging is reported as unsupported until the DxgKrnl probe has been looked at.
- Busiest functions are named for Unity IL2CPP only; other games show addresses.
- Image-load and memory-request trace flags are on whenever the kernel trace runs, with a retry without them.
- Deeper analysis refuses encrypted code only where Ghidra would be used.
- NVAPI's headers name no "background maximum frame rate" or "Ultra" low latency; the nearest settings are read.
- No Steam `shadercache` folder rule in the inspection; recordings do measure that folder.
- Spool and database growth were not measured, so the spool default is unchanged.
- The thread list is read every 30 seconds, not every second, because listing costs about 70 ms of processor time here.

PresentMon (checked 2026-12-29): latest release 2.6.1, issue #758 still open; nothing to adopt.

## Earlier work: docs/plan/GAME_ANALYSIS_PLAN.md
| Work package | Status |
|---|---|
| WP1 make "Deeper analysis" usable | **done** 2026-12-23 (below) |
| WP2 ship REA, and its runner | **done** 2026-12-23 (below) |
| WP3 results into evidence | **done** 2026-12-23 (below) |
| WP4 explanations, app and command line | **done** 2026-12-23 (below) |
| WP5 documents, package, release check | **done** 2026-12-23 (below); live test is the user's |

### WP1 (done 2026-12-23)
- Added `deep.java_path`, a "Program analysis tools" panel in Preferences (folder pickers that accept a ZIP's outer
  folder), a link from the profile page, readable names and a "Program code (Ghidra)" group for Ghidra results, and a
  user-guide section.
- Checked: with `JAVA_HOME` and `GHIDRA_INSTALL_DIR` unset, the test renderer was analyzed from saved folders only
  (Ghidra 12.2, JDK 25.0.5.1, 76 s, 16 evidence rows); screenshots showed no stored rule id.
- `x64-debug` and `x64-release` `-Suite fast`: 816 tests, 0 failures, 0 skipped each. `x64-release` `deep_real`: 6 passed.

### WP2 (done 2026-12-23)
- `tools\bootstrap-rea.ps1` (called by `bootstrap.ps1`) downloads and verifies REA 7.1.0 and Node.js 24.24.0 into
  `external\`. `tools\trim-rea.ps1` wrote `third_party/rea/files.txt`: 955 files, 17.6 MB. The registry tarball matched an
  `npm install --ignore-scripts --omit=optional` tree file for file (only npm's `.bin` shortcuts were extra).
- `OwnedProcess` moved to `src/platform` (own commit), then given an explicit environment, a priority class and a peak
  memory reading. `src/inspection/rea/`: `discoverRea`, the two-command runner, and a reader that parses the report while
  it arrives and checks the SHA-256, `evidence_format` and `operation`.
- Node's `--permission` works with read rights on single files (paths resolved first), so the folder-wide fallback in the
  plan was not needed. The work folder also needs read access: REA looks for its user settings file there.
- Licences: nothing shipped asks for a source offer (`docs/THIRD_PARTY.md`, notices generated by `cmake/package.cmake`).
- `x64-release-desktop` and `tools\package.ps1`: ZIP 52.4 MB (was 14), 992 files, REA files all listed and unchanged.
- `-Suite fast`: 828 tests, 0 failures, 0 skipped in `x64-debug`, `x64-release` and `x64-asan`. `rea_real`: 4 passed in
  each of the three. `x64-release` `capture_real`, one at a time: 28 tests, 0 failures (kernel-tier ETW tests skip
  without elevation).
- 10 MB case (`UnityEditor.CoreModule.dll`, 6,840 types, 268,873 calls, 99 MB of report): `x64-release` 15.6 s, REA peak
  1,633 MB, the reading process grew 3 MB. (Under AddressSanitizer it grows 613 MB, so the limit is not asserted there.)
- The trimmed copy and the full package gave identical answers in eight success and failure cases. No TCP connection
  belonged to the child during a run, and the game and REA folders were unchanged afterwards.
- Not tested: IL2CPP metadata versions other than 31 (REA's repository has no usable files).

### WP3 (done 2026-12-23)
- `src/inspection/gamecode/`: decides the kind of game, reads Unity Mono and .NET assemblies and Unity IL2CPP through the
  two REA commands, builds a call graph, and writes `game_code` evidence rows from the versioned list in
  `rules/code_rules.json`. Other programs still go to Ghidra. It refuses while the game is running.
- The desktop app and `ludoris-cli inspect --deep` use one factory (`src/application/deep_analyzer.cpp`). The profile has
  a ninth area, "Game loop and frame pacing", and a "Game code" reference group. Plain-word explanations are WP4.
- CLI run on both Unity fixtures (files only, never started): Mono 9 rows, IL2CPP 13 rows, all Appendix A facts present.
  IL2CPP also reports the frame rate setting, which the plan expected it might miss.
- Differences from the plan:
  - A small IL2CPP function with no unwind entry (a leaf) is scanned for its final jump only, up to 64 bytes. Without this
    `ChunkStreamer.ReadBlocking > File.ReadAllBytes` was missed.
  - .NET method signatures come from a `methods` section in the same REA run, not a second `--type` run.
  - "Scrambled names" also needs at least 20 classes, so a tiny game with short names is not flagged.
- `-Suite fast`: 848 tests, 0 failures in `x64-debug`, `x64-release` and `x64-asan`. `gamecode_real` + `rea_real`: 6 passed
  in each. `x64-release` `capture_real` (one at a time): 28, 0 failures, 6 skipped (need elevation); `deep_real`: 6 passed.
  `x64-release-desktop` builds. Both check scripts OK.

### WP4 (done 2026-12-23)
- `src/application/code_explain.{h,cpp}`: one to four plain sentences for each profile area, made when the page is shown,
  from game code, Ghidra, imports and files. Each rule in `code_rules.json` has a `can` phrase. A test sweeps every rule
  and area for words that would claim behavior or cost.
- Structure page: the explanation above the references, a coverage line, call chains one step per line, per-frame ones
  first. The right-hand panel now scrolls (text was clipped at 960x640). The "Deeper analysis" dialog says what will read
  this game, and that some licence terms forbid it.
- `ludoris-cli inspect --deep` uses the same analyzer; the JSON gained rows only.
- Dev screenshots on both Unity fixtures, a native program (Ghidra) and a copy of the IL2CPP fixture with damaged
  metadata, at 1340x900, 960x640 and 150 % scaling. Accessibility audit: no findings. The harness exits 1 on a data folder
  without recordings, as before.
- `-Suite fast`: 857 tests, 0 failures, 0 skipped in `x64-debug`, `x64-release` and `x64-asan`. `gamecode_real` +
  `rea_real`: 6 passed in each. `x64-release-desktop` builds. Both check scripts OK.

### WP5 (done 2026-12-23)
- User guide, limitations, architecture, command line, live testing and package README updated. Measurements:
  `docs\validation\game-analysis.md`.
- `tools\package.ps1`: `Ludoris-0.1.0-win64.zip`, 52.7 MB, 992 files, sha256 `bc0b763b…`.
- `tools\smoke.ps1` now runs from a folder with spaces and non-English letters and also runs the deeper analysis on both
  Unity fixtures with the packaged REA (9 and 13 rows). Passed.
- `-Suite fast`: 857, 0 failures, 0 skipped in each of `x64-release`, `x64-debug`, `x64-asan`. `-Suite real`: 85 / 84 / 84,
  0 failures; skipped 6 / 6 / 7 (ETW tests that need elevation or no tracing rights, and one overhead test under ASan).
- `tools\e2e.ps1`, `ui-lifecycle.ps1` and `ui-lifecycle.ps1 -CloseWhileRecording` passed. Both check scripts OK.
- **Left for the user:** the live test on real games (`docs\live-game-testing.md`, "Deeper analysis").

## Path argument for ludoris.exe (2026-12-23, asked for by the user)
- `ludoris.exe [path]` opens **Add game** with that program or folder chosen; nothing is read until **Inspect game files**.
  A second start hands its path to the running window (shared memory in `SingleInstance`, guarded by its mutex), also when
  that window is in the tray. Two or more paths show a message. User guide updated.
- `-Suite fast`: 859 tests (2 new), 0 failures in `x64-debug`, `x64-release` and `x64-asan`. The real suite was not rerun.
- Built `x64-release-desktop` driven through Windows UI Automation on a data folder under `.data`, with the test renderer
  as the program: path at start, second start with a relative folder path, **Inspect game files**, and two paths. Passed.
  Dragging onto the icon in File Explorer was not tried.
- `tools\package.ps1`: 52.7 MB, 992 files, sha256 `9fc7714e...`; `tools\smoke.ps1` passed. `check-placeholders` OK.

## Finding games that are running (2026-12-23, asked for by the user; D-9)
- **Add game -> Running programs...** lists programs that have a window; the chosen one's path is filled in.
- While watching, a full-screen program that is not in the library is offered: Windows notification, a bar in the window
  and two tray buttons. It is added only on a yes. New preferences `background.offer_new_games` (on) and
  `background.ignored_programs`. The Add page now scrolls when the window is short.
- `-Suite fast`: 866 tests (7 new), 0 failures in `x64-debug`, `x64-release`, `x64-asan`. `ui-lifecycle.ps1` and
  `ui-lifecycle.ps1 -Watch` passed. The real suite was not rerun. `check-placeholders` OK.
- Built `x64-release-desktop` driven through UI Automation, data under `.data`, the test renderer (borderless) as the
  game: offered, **Add and record**, window went to the tray, one report saved (with `pretend-game` in the library); and
  picking a windowed renderer from **Running programs**. Rendered at the minimum window size.
- Not checked: the Windows notification itself and clicking it, the tray panel buttons, a real game.

## Ghidra and Java in the download (2026-12-24, D-10)
The user asked for deeper analysis to need no setup. The portable ZIP now carries Ghidra 12.2 and Temurin JDK 25.0.5,
trimmed by leaving files out (`third_party\ghidra`, `tools\bootstrap-ghidra.ps1`). Measurements:
docs/validation/bundled-tools.md.
- A folder chosen in Preferences wins; the shipped Java comes before `JAVA_HOME` and `PATH`.
- Trimmed against full: identical results on four self-built programs; 10 runtime functions unnamed in a `/MT` one.
- Found while checking it, both fixed: Java cannot run from a folder whose name lacks a code-page character (now said
  plainly), and a game in such a folder could not be analyzed, with a user's own Ghidra too (now a temporary copy).
- `-Suite fast`: 870 tests, 0 failures in `x64-debug`, `x64-release`, `x64-asan`. `deep_real` 8/8 (debug).
  `package.ps1` OK: 228.1 MB, 2769 files. `smoke.ps1` passed. The real suite was not rerun.
- Publishing the ZIP means offering the two source archives `package.ps1` puts beside it (JDK and JavaHelp).

## Known limitations
See docs/LIMITATIONS.md (and the "Not checked" list in docs/validation/release.md). Deviations D-1 to D-6 are listed there too; rationale in MASTER_PLAN §3.3.

## Commands
```
powershell -File tools\bootstrap.ps1
powershell -File tools\build.ps1 -Preset x64-release
powershell -File tools\test.ps1 -Preset x64-release -Suite fast
out\build\x64-release\bin\ludoris-cli.exe doctor
powershell -File tools\build.ps1 -Preset x64-release-desktop
powershell -File tools\e2e.ps1
powershell -File tools\package.ps1
powershell -File tools\smoke.ps1
```

## Host capability state (2026-12-23)
- Not elevated; member of Performance Log Users, so PresentMon capture works without elevation.
- The kernel trace (per-thread CPU, hard faults, disk attribution) needs an elevated run; without one it is recorded as denied.
- RTX 5090 (driver 621.47) plus AMD iGPU present.

Fixes after a live recording of an Unreal game with frame generation (2026-12-30; no schema change):
- Generated frames were counted like rendered ones in the busy shares, so the graphics card looked idle half of the time and
  the processor side was named as the limit. Presents with next to no processor or graphics time, making up 35 to 80 % of a
  window, are now merged into the rendered frame that follows them (rules/1.3.0, also used by the report's busy share). A new
  informational rule D16 says frame generation was on and how many frames the game rendered; the flow view shows that rate and
  the verdict says the frame rate includes generated frames. Frame rate numbers elsewhere are still of all frames presented.
  Recordings analysed by older rules are analysed again when first opened.
- PC Latency readings of 500 ms or more are left out (stale markers while a game shows a menu or loads).
- "Development build" is no longer concluded from a program name that says nothing about the build.
- Unreal settings are also found for a renamed program in `<Project>/Binaries/Win64` and under `Documents/My Games/<game>`;
  a list of values on one line is read, and `LimitFrameRate=False` switches the frame limit off.
- `test.ps1 -Preset x64-debug -Suite fast` 1054/1054. Checked on a temporary copy of the user's data, deleted afterwards.

Packed storage (2026-12-31, asked for by the user: keep every recording, make it smaller; schema 8):
- Frames and sensor samples are stored as compressed blocks of 4096 rows, column by column, with nothing rounded
  (`src/storage/packed.cpp`). Equal columns of different streams or channels are stored once. `frame_intervals` and
  `sensor_samples` are now read-only virtual tables over the blocks and the not yet packed rows, so queries are unchanged.
- New recordings are written packed. Earlier ones are packed in the background when the app starts, or with
  `ludoris-cli maintenance compact`; the file is then rewritten to give the space back. The write-ahead log is limited to 64 MB.
- Nothing is ever removed or rotated out (the user's choice). zlib was already shipped.
- `test.ps1 -Preset x64-debug`: fast 1063/1063, real 87 with 0 failures and 6 skipped. A temporary copy of the user's data was
  packed and compared row by row with the original: identical, and the file about twelve times smaller.
