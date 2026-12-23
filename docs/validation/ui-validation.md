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
