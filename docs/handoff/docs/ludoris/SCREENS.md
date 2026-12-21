# Ludoris UI guide

Open [Ludoris.html](ui/Ludoris.html) for the clickable catalogue. Use the toolbar selector or arrow keys outside text fields. Switch Grid/List inside My games. Search, filter, sort and open a game. Cyberpunk 2077 is the full demonstration. Other entries show partial states. No real file selection, telemetry or settings changes occur.

[The 17-page PDF](ui/Ludoris.pdf) shows both library layouts separately. The HTML has 16 main destinations because the two layouts share one destination. The final three PNGs below capture interactions outside the PDF. The compact [source](ui/catalogue-source.html) uses a relative path to the [cover artwork](ui/assets/game-artwork.png). Keep the assets folder beside it. The full HTML embeds the image and works on its own.

## Screen map

| Reference | Interaction and purpose |
| --- | --- |
| [01 · My games grid](ui/screens/01-my-games-grid.png) | Default visual browsing. Four covers, a game count and results or state. Use a shared library data set. |
| [02 · My games list](ui/screens/02-my-games-list.png) | Compact comparison table. Preserve search, filter, sort and selection on layout change. Remember the preferred view. |
| [03 · Add game](ui/screens/03-add-game.png) | Explicit selection of a file or folder. Explain read-only scope and allow cancellation. |
| [04 · File inspection](ui/screens/04-file-inspection.png) | Present detected facts and gaps. Link evidence and a possible follow-up recording. |
| [05 · Hardware profile](ui/screens/05-hardware-profile.png) | Selected NVIDIA GPU, CPU, RAM and storage. Show an on-demand snapshot. |
| [06 · Before you play](ui/screens/06-before-you-play.png) | State the target and render conditions. Only show a range when supported by matched sessions. |
| [07 · Capture setup](ui/screens/07-capture-setup.png) | User arms a single game. Make capture cost, duration, scope and stop conditions visible. |
| [08 · System tray](ui/screens/08-system-tray.png) | User-opened tray panel. The illustrated desktop is explanatory. Never display a panel over a game automatically. |
| [09 · Session report](ui/screens/09-session-report.png) | Show average performance and slow frames together. Allow drill-down on the selected event. |
| [10 · Trace inspector](ui/screens/10-trace-inspector.png) | Align frame time, GPU busy, CPU activity and file reads. Distinguish a detailed repeat run from the baseline. |
| [11 · Findings and retest](ui/screens/11-findings-and-retest.png) | Explain likely limits, unresolved events, supporting observations and one reversible test. |
| [12 · Compare builds](ui/screens/12-compare-builds.png) | Keep conditions visible. Solid marks represent actual sessions. Ranges represent estimates. |
| [13 · Limited mode](ui/screens/13-limited-mode.png) | Show why capture is unavailable. Keep offline functions accessible. |
| [14 · Privacy and overhead](ui/screens/14-privacy-and-overhead.png) | Control data retention, startup and monitoring defaults. Avoid idle polling and intrusive behavior. |
| [15 · Session history](ui/screens/15-session-history.png) | Compare repeatable runs and mark recordings with additional instrumentation. |
| [16 · Structure and evidence](ui/screens/16-structure-and-evidence.png) | Link structural claims to evidence. Imports by themselves do not show runtime behavior. |
| [17 · Retest comparison](ui/screens/17-retest-comparison.png) | Show how a single change affected both average performance and the slowest frames. |
| [18 · Game overview](ui/screens/18-game-overview.png) | Right-side detail drawer opened from a game. Escape closes it and returns focus to the previous game. |
| [19 · Filtered library](ui/screens/19-filtered-library.png) | With reports filter applied to the grid. Preserve the same subset when switching to List. |
| [20 · No matches](ui/screens/20-no-matches.png) | Empty search results. Offer one action to clear the query and filters without deleting anything. |

## Visual language

- Use the charcoal shell, minimal title bar, slim left navigation and lime [Ludoris mark](ui/assets/ludoris-mark.svg). The desktop content is the dark application window inside each plate. Exclude the outer page and review controls.
- Reference window size is 1360 × 790 design pixels. The top bar is 56 px, navigation 210 px and content side padding 32 px. Let columns adapt to window width and scaling. Keep the catalogue's visual hierarchy at narrower sizes.
- Use Segoe UI or a suitable native equivalent. Headings use semibold weight, numeric columns use tabular figures and short technical annotations use a monospace face. Preserve contrast and keyboard focus.
- Palette from the prototype: background #101316, panels #191D20, separators #303539, primary text #F4F6F7, secondary text #AFB9C1, action lime #C0F572, estimate blue #86C5FF, warning amber #FFB270 and trace violet #C0ABFF. Pair color with text or symbols.
- The grid uses four flexible columns in the reference window with 18 px gaps and a persistent action row. List columns cover game, last capture, average FPS, 1% low and status. Missing metrics use a dash. The latest design replaces the original full-width hero.
- The four-panel concept art is ordered from left to right as city, racing, western and fantasy. Use it to reproduce mockups. Production should handle unavailable artwork and use assets with appropriate permissions.
