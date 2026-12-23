# UI validation (U1)

Screens are rendered by the developer harness (`x64-desktop-dev` preset, `ludoris.exe --data-dir <dir>
--dev-screenshots <outdir>`) without showing a window, and compared by eye with the plates in
`docs/handoff/docs/ludoris/ui/screens/`. The data is a copy of an end-to-end run against the self-owned test renderer;
every image carries a "DEV DATA" banner. No real game is involved.

## 2026-12-23: first six screens (1360x790 design pixels, 150 % display scale)

| Plate | Result |
| --- | --- |
| 01 grid | Layout, type and colours match. Cards without player artwork show initials. |
| 02 list | Columns and row layout match. |
| 03 add game | Matches, with two added buttons (choose file, choose folder) beside the drop zone. |
| 04 file inspection | Matches. Rows are what the inspection found (adds Engine; no city art). |
| 16 structure and evidence | Matches. Eight areas, so the list scrolls. |
| 18 overview | Matches. Offers artwork and removal; report and capture actions arrive with those screens. |
| 19 filtered, 20 no matches | Render and behave as described. |

Differences that are intentional:
- No illustrative artwork or sample figures from the catalogue.
- Navigation entries and links appear only once the screen behind them exists.
- Library search, filter and sort run in the database query (tested in the backend); grid and list share one model and
  one selection. The plan named a `QSortFilterProxyModel` for this.

Not yet checked: keyboard-only walkthrough, screen reader names in Narrator, 100/125/200 % scaling, window snapping and
resize behaviour of the custom title bar on screen, drag and drop, file dialogs.

## 2026-12-23: hardware profile

| Plate | Result |
| --- | --- |
| 05 hardware | Matches. Video memory type and memory channel mode are not reported by any source used, so the type is left out and channels read "Unknown". "See game estimate" and "Compare configurations" arrive with those screens. |

## 2026-12-23: remaining screens (U1)

Rendered from a copy of an end-to-end run (eight recordings of the test renderer). The capture screen ran its real,
read-only preflight on this PC.

| Plate | Result |
| --- | --- |
| 06 before you play | Matches. Shows the measured range of the comparable recordings; no target was set, so none is drawn. |
| 07 capture setup | Matches. Adds "Stop when the game exits" and shows the preflight's warnings above "Arm capture". |
| 08 tray panel | Idle and recording states rendered; the recording state comes from the lifecycle run below. |
| 09 session report | Matches. A video memory peak under 1 GB is stated in MB so that it does not read as zero. |
| 10 trace inspector | Matches. CPU and file tracks are one-second samples and are drawn as such; no cause is claimed. |
| 11 findings and retest | Matches. Rules that could not run are listed with the reason. |
| 12 compare builds | Only cards with evidence get a bar: one, on this data. "Check another card" and "Import a reference" added. |
| 13 limited mode | Matches. Reached from Preferences. The automatic route (frame timing or trace rights missing) was not observed, because this PC has both. |
| 14 preferences | Matches. "Watch for game launches" is shown disabled with the reason (deviation D-1). |
| 15 session history | Matches. |
| 17 retest comparison | Matches. |

Defects found by rendering and fixed: replaced content stayed visible under limited mode; a second footer note in the
library; the drawer squeezed its rows on a short window; the compare side panel was clipped; a ticks-only axis drew an
empty bar; field names such as `render_scale` appeared in a sentence.

The test-conditions dialog (not a catalogue plate) is rendered too; every value can be left "Not stated".

## 2026-12-23: window sizes, scaling, keyboard (U2)

- Every screen was rendered at 100, 125, 150 and 200 % (`QT_SCALE_FACTOR`; 150 % is the display's own setting) and at
  the minimum window size of 1040 x 640. At the minimum, the hardware and drawer contents scroll. The window never
  opens larger than the screen's work area. These are offscreen renders: moving a window between monitors of different
  scale was not tried.
- A title of 110 characters is elided in grid and list and wraps in the drawer. Games without artwork show initials.
- Keyboard and names, checked in code on all screens: every visible, enabled button, field, list and interactive chart
  accepts Tab focus and has a name (text or accessible name). The drawer keeps focus while open and closes with Esc.
  A hands-on keyboard walk and a Narrator pass were not done.

## 2026-12-23: capture through the interface (U2)

`tools\ui-lifecycle.ps1` (developer build, self-owned test renderer as the game). The capture screen's "Arm capture"
button is clicked, the script starts the renderer, and the run ends through the tray panel's "Stop & review".

| Check | Result |
| --- | --- |
| Window after arming | hidden (preference "Minimize during capture") |
| Foreground window while recording | never Ludoris (77 samples, every 250 ms) |
| Visible top-level windows of ludoris.exe while recording | none (77 samples) |
| Session | completed, `user_stop`, report opened |
| CPU of ludoris.exe while recording, including collection | 0.3 to 0.6 % of one core over three runs; interface thread at most 0.08 % |

`-CloseWhileRecording` ends the run with the window's close button: Ludoris asked (Stop & save, Discard, Minimize to
tray, Cancel), saved the session on "Stop & save" and exited by itself.

Qt 6 closes all windows from inside `quit()`, which the close handler refuses; the handler and the tray's Quit
therefore end the event loop with `exit()`.

The command-line end-to-end run (`tools\e2e.ps1`) passed again with the same build of the services.

Added after the runs above (2026-12-23):
- The session report's frame chart opens the timeline at the clicked moment (Enter opens the longest stall). The report
  screen and the accessibility pass were re-rendered; the click itself was not exercised.
- The game drawer checks the saved program file when opened. With the file moved, it showed "File missing" and "Locate
  the program…" (screenshot checked). The file picker step was not exercised; the relocate service has unit tests.

Watch for game launches (2026-12-23), `tools\ui-lifecycle.ps1 -Watch` against the test renderer:
- Nothing was armed and no window was created on screen. 156 outside samples: never foreground, no visible window.
- The recording started by itself (18.4 s of a 20 s renderer run were recorded), ended with `target_exit`, and nothing
  else started in the 20 s after. A second `ludoris.exe --background` exited with code 0.
- Not exercised: the sign-in start itself, a second start that brings the window forward (the signal has a unit test),
  and a game that was updated (the inspection and the watcher have unit tests, not a run through the interface).

Found while adding it, and fixed:
- **No on/off setting in Preferences was ever saved.** The window wrote text where the store requires a boolean, and
  the error was ignored. Affected: all seven switches. Regression test: `Settings.EveryOnOffSettingSurvivesReopeningTheStore`.
- **A game updated after it was added could not be recorded again,** even after inspecting it, because the profile kept
  the old file's identity. Regression tests in `InspectionServiceTest`.

Not done:
- A paired frame-time overhead measurement with the interface open: `tools\overhead.ps1` needs the display on, and the
  monitor was off for this session. The command-line measurement in `overhead.md` uses the same capture service.
- The tray icon and its popup on the real taskbar (the panel is rendered and its buttons clicked in-process).
- Not exercised by automation: file pickers, the test-conditions and delete confirmations, export and delete from
  session history, drag and drop, "Start with Windows" from the toggle (the registry write has a unit test), window
  snapping.

## 2026-12-23: in-game readout

Plates: none (the readout is not in the catalogue). Rendered by the harness as `22-readout` and `23-readout-no-frames`,
and photographed over the running test renderer by `tools\ui-lifecycle.ps1 -Overlay`.

| Check (seen from outside Ludoris) | Result |
| --- | --- |
| `-Overlay`: armed capture, windowed renderer | In all 64 samples while recording: the only visible Ludoris window, topmost, click-through, no-activate, inside the renderer's window, never foreground, a point in its middle belongs to the renderer. Hidden while the renderer was minimized, back after. |
| `-Watch -Overlay`: automatic recording | Same checks passed. |
| Number shown | 94 FPS, 10.6 ms at 6 s; the saved recording holds 1887 frames in about 20 s. |
| Preferences | Switch and corner picker under "In-game readout". |

Presentation, `tools\ui-lifecycle.ps1 -Watch -Borderless -GpuLoad 3000`, one run each, RTX 5090, 3840x2160 at 240 Hz:

| | Without readout | With readout |
| --- | --- | --- |
| PresentMode | Hardware Composed: Independent Flip, 2596 of 2596 | Hardware Composed: Independent Flip, 2599 of 2599 |
| MsBetweenPresents mean / P99 | 6.99 / 7.52 | 7.01 / 7.82 |
| MsUntilDisplayed median | 27.7 | 27.7 |

The renderer was borderless and topmost, not focused. Not checked: a real game, exclusive fullscreen, a second monitor,
a card or display without hardware overlay planes, HDR, anti-cheat.
