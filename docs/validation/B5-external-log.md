# B5 external frame-log reader (cross-check input)

Status: implemented and tested against synthetic data only. No real PresentMon or FrameView log was read.

## What was built
A read-only reader for per-frame logs that **another tool** produced and the user supplied, so a Ludoris session can be
cross-checked against a trusted external log. It runs in `ludoris_analysis` and cannot link `ludoris_capture`, so it is an
independent implementation that follows the live pipeline's conventions (`src\capture\presentmon\*`).

| File | Purpose |
|---|---|
| `src\analysis\external\external_frame_log.h/.cpp` | API, format detection, row handling, report, `describeFormat()`, JSON |
| `src\analysis\external\log_csv_reader.h/.cpp` | Incremental CSV record reader (internal) |
| `tests\external\external_frame_log_test.cpp` | 43 tests, all inputs generated in the test code |

API: `parseExternalFrameLog(std::istream&|std::string_view, ParseLimits, ParseOptions) -> Result<ExternalFrameLog>`.
It does no file or process access; the caller supplies bytes. Nothing is launched, elevated or written.

### Result
- `format`: `presentmon_v2_default | presentmon_v1 | presentmon_v2_metrics | frameview`. An unrecognized header is the error
  `unsupported_format`; a recognized layout without its required columns is `schema_mismatch`.
- `series`: one entry per `(ProcessID, SwapChainAddress)` (hex `0x..` and decimal spellings are the same key), each with
  separate vectors in ms and optional timestamps (`TimeInSeconds`, `TimeInQPC` / `QPCTime` / `CPUStartQPC`):
  - `appPresent` from `MsBetweenPresents`;
  - `displayed` from `MsBetweenDisplayChange`, displayed rows only;
  - `appFrame` from `MsBetweenAppStart` (v2 `FrameTime`), only when the column exists;
  - `pcLatency` from `MsPCLatency` (FrameView).
- `columns`: which source columns exist, so "column absent" is distinguishable from "all values missing".
- `metadata`: GPU, CPU, Resolution and Runtime (first usable value, short ASCII). The Application text is kept only as a
  short per-stream label with the directory part removed.
- `report` (counts only): rows read/accepted, parse errors, unreadable cells, NA cells per mapped column, invalid durations
  (total and per column), duplicate rows, collapsed display-instance rows, dropped rows, unknown display status, rows of other
  processes (needs `ParseOptions::targetProcessId`), invalid timestamps, timestamp regressions, oversized records, truncated tail,
  streams, known-but-unused columns, unknown column count and (at most 32, sanitized) names.
- `to_json(report)`, `to_json(metadata)`, `to_json(format)`, `describeFormat()` and `describeFormat(format)`.

### Behaviour
- Columns are found by header name, case-insensitively; order is irrelevant. All layouts are read through the same logical
  columns (aliases: `PresentRuntime`/`Runtime`, `TimeInQPC`/`QPCTime`/`CPUStartQPC`, `MsUntilDisplayed`/`DisplayLatency`,
  `MsBetweenAppStart`/`FrameTime`).
- NA, `N/A` and blank cells are missing and stay missing (a missing timestamp is `NaN` / `INT64_MIN`, never 0).
- A duration that is zero, negative, infinite, NaN or out of range is excluded and counted, never turned into 0. Text that is
  not a number is counted as an unreadable cell and ignored.
- Display instances: in default mode rows sharing `(SwapChainAddress, PresentId)` are one present for `appPresent` and
  `appFrame` (the first row is used, like `frame_normalizer.h`); every displayed row still counts for `displayed`. Rows
  identical in `(PresentId, MsUntilDisplayed, MsBetweenDisplayChange, VidPnSourceId, LayerIndex)` are exact duplicates and are
  dropped and counted. Equal durations are never deduplicated. Without `PresentId`, rows identical in timestamp and durations
  are duplicates. Dedupe windows are bounded (512 rows, 8192 presents per stream).
- Displayed vs dropped: `Dropped` column if present (1 dropped, 0 displayed; anything else is "unknown" and excluded from
  `displayed`); otherwise `MsUntilDisplayed` (or `DisplayLatency`) NA means not displayed; otherwise `MsBetweenDisplayChange` NA.
- An unterminated last record is **discarded and counted** (`truncated_tail_rows`), even if it has the right cell count, because
  its last cell may be cut. Only a header-only file without a trailing line end is accepted. The tools write a line end after
  every row, so this loses nothing from a complete log.
- Encoding: UTF-8 with or without BOM. UTF-16/32 (BOM, or NUL bytes interleaved with ASCII at the start) is rejected with a
  clear error and the advice to re-export as UTF-8.
- Hard caps (the caller can lower, never raise): 64 MiB, 10 M rows, 4096 columns, 65 536 streams; defaults 64 MiB, 2 M rows,
  512 columns, 1024 streams, 64 KiB per record. A longer record is skipped and counted; a longer header, too many
  bytes/rows/columns/streams is `limit_exceeded`. Memory is bounded by these caps.
- Privacy: errors contain fixed text and counts only (no column names from the file, no paths). Unknown column names that look
  like paths are replaced by `[path-like name]`; all labels are printable ASCII (non-ASCII becomes `?`), so JSON dumps are always
  valid UTF-8. The report JSON has no application name.

## Documented column semantics relied on, and sources
Sources: NVIDIA FrameView 2.0 user guide (log file section and header table), the FrameView README column tables (both are
NVIDIA's proprietary documents and are **not** reproduced here; only column names and paraphrased meanings), and the PresentMon
2.6.1 integration facts in `docs\plan\MASTER_PLAN.md` section 3.4a (summarized from the README and source).

| Column | Layout | Meaning relied on | Source |
|---|---|---|---|
| `ProcessID`, `SwapChainAddress` | all | Process and swap chain that called Present; the stream key | FrameView guide; PresentMon 3.4a |
| `Application` | all | Name of the process that presented; used only as a short label | FrameView guide; 3.4a |
| `GPU`, `CPU`, `Resolution`, `Runtime` | FrameView | Retail GPU/CPU name, output resolution, present runtime, per frame | FrameView guide |
| `Dropped` | FrameView, v1 | 1 = frame dropped, 0 = displayed; MsUntilDisplayed is 0 when dropped | FrameView guide and README |
| `TimeInSeconds` | FrameView, v1 | Time of the Present call in seconds since recording started | FrameView guide |
| `MsBetweenPresents` | all but v2 metrics | Time between this Present and the previous one, ms | FrameView guide; 3.4a |
| `MsBetweenDisplayChange` | all but v2 metrics | Time between this frame being displayed and the previous one, ms | FrameView guide; 3.4a |
| `MsUntilDisplayed` / `DisplayLatency` | default, v1, FrameView / v2 | Present-to-display time; NA means not displayed (PresentMon) | FrameView guide; 3.4a |
| `MsPCLatency` | FrameView | Input-to-display latency in ms; `NA` in unsupported titles or menus | FrameView guide and README |
| `TimeInQPC`, `QPCTime`, `CPUStartQPC` | PresentMon | Raw QPC ticks at present start | 3.4a |
| `MsBetweenAppStart` / `FrameTime` | default / v2 | App frame time, the `app_frame` domain | 3.4a |
| `PresentId`, `VidPnSourceId`, `LayerIndex` | default | Display-instance identity; rows of one present share `PresentId` | 3.4a |
| Sampled sensors (`GPU<n>Clk(MHz)`, `GPU<n>Util(%)`, `GPU<n>Temp(C)`, `NV Pwr(W) (API)`, `CPUClk(MHz)`, `CPUUtil(%)`, `CPUCoreUtil%[n]`, battery, `Perf/W ...`) | FrameView | Sampled at intervals, not per frame; recognized and **ignored** | FrameView guide and README |
| `AllowsTearing`, `SyncInterval`, `PresentFlags`, `PresentMode`, `MsInPresentAPI`, `MsRenderPresentLatency`, `Render Queue Depth`, `Frame Gen Multiplier`, CPU/GPU busy/wait columns | various | Recognized and ignored | FrameView guide; 3.4a |

Format detection: `FrameTime` present -> v2 metrics; `Dropped` + `MsBetweenPresents` + any FrameView marker (`GPU`, `CPU`,
`Resolution`, `MsPCLatency`, `Render Queue Depth`, `Frame Gen Multiplier`, `MsRenderPresentLatency`, `GPU<n>...`) -> FrameView;
`Runtime` or `Dropped` without `PresentRuntime`/`MsBetweenAppStart` (and with `MsBetweenPresents`) -> v1; otherwise any
PresentMon default column -> default. FrameView_Summary.csv is out of scope and is rejected as `unsupported_format`.

## Commands run and results
```
. .\tools\dev-env.ps1
cmake --build --preset x64-release --target ludoris_external_tests
out\build\x64-release\bin\ludoris_external_tests.exe        -> 43 tests, PASSED
cmake --build --preset x64-asan --target ludoris_external_tests
out\build\x64-asan\bin\ludoris_external_tests.exe           -> 43 tests, PASSED (needs the MSVC ASan runtime dir on PATH)
powershell -File tools\check-placeholders.ps1               -> OK
```
The first release build was blocked by in-progress files of the concurrent metrics work (not touched); it was retried once
they compiled. `/W4 /WX` is clean for the new files.

Test coverage: both PresentMon layouts plus v1 and the FrameView header; header reordering and case; NA/blank cells;
0/negative/NaN/inf/out-of-range durations; unreadable numbers; dropped rows (default and Dropped column); display-instance
collapse; exact duplicates vs equal durations; multiple swap chains and processes and the process filter; quoted cells (commas,
escaped quotes, embedded CRLF), CRLF and LF; BOM; UTF-16 LE/BE with and without BOM; truncated and unterminated last rows; open
quote at end; empty, blank and header-only files; unknown header; missing required columns; wrong cell count and bad keys;
byte, row, column, stream, record and header caps (including the 64 MiB hard cap against a larger caller limit); a 3 MiB cell;
an unterminated quote; embedded NULs and binary garbage; 100 extra columns; chunk boundaries across 64 KiB reads (3000 rows);
and that errors, report JSON, metadata and descriptions never contain a path or user name.

## Limitations (read before relying on it)
- **Everything here is verified against documentation and synthetic inputs only.** No real PresentMon or FrameView CSV was
  parsed (a real PresentMon capture needs the rights step of B3; FrameView is not installed and Ludoris never launches it).
  Header spelling, `Dropped` polarity, NA spelling and the "`MsUntilDisplayed` is 0 when dropped" rule come from the
  documents. A real log may differ in column order, extra columns or version-specific names; unknown columns are tolerated,
  but a renamed required column would be reported as `unsupported_format` or `schema_mismatch`.
- `presentmon_v2_metrics`: only `app_frame` is produced. The v2 "displayed" column is not mapped (the live field map does not
  use it either), so `displayed` and `appPresent` are empty there (`columns.*` is false).
- Frame-generation frames are not classified (`FrameType` is ignored), so app domains of a frame-generation game may include
  generated presents. FrameView's `Frame Gen Multiplier` is recognized but not used.
- Timestamps are present-start times, not display times. A timestamp regression is counted, not repaired. The reader does not
  align the external log to a Ludoris session clock; that is the caller's job.
- Numbers must use `.` as the decimal separator (as both tools write). Locale-converted files (for example saved by a
  spreadsheet with a comma decimal) are reported as unreadable cells.
- Durations above any plausible range are not clamped; only zero, negative and non-finite are excluded.
- NA counts are kept for the mapped columns only, not for sampled sensor columns.
- A log with no `ProcessID` or `SwapChainAddress` column is rejected.

## Cross-check against a stored session (added 2026-12-22)

`src\analysis\crosscheck\crosscheck.{h,cpp}`, tests in `tests\external\crosscheck_test.cpp` (9 tests, synthetic series and a
temporary SQLite store), CLI `ludoris-cli sessions crosscheck <session-id> --external <csv> [--pid N] [--swapchain-key K]`.

- Both sides are summarized by the same `computeFrameMetrics` (metrics/1.0.0, `percentile_reciprocal`). A difference is a
  difference in the data, never in the formulas.
- Per domain that both sides have (`app_frame`, `app_present`, `displayed`): average FPS, P50, P95, P99, 1% low, active
  seconds and eligible frame count, with `(ours - theirs) / theirs * 100`. An unknown side or a zero external value gives a null
  difference with a reason, never 0. The 1% low is compared only when both sides have at least 100 intervals.
- Verdict: `agree` (average FPS within 2 % and P99 within 5 %), `close` (5 % / 10 %), otherwise `differ`; `not_comparable`
  below 10 intervals on either side. A verdict without a comparable tail is never better than `close`. The thresholds are
  written into every result.
- `sameWindowLikely` is true when the two active durations are within 10 %. When false the comparison is labelled
  "only indicative": two logs of different gameplay cannot be expected to agree.
- Domains present on one side only are listed (`domainsOnlyInOurs`, `domainsOnlyInTheirs`), never compared.
- The result always carries the caveat that agreement between two tools watching the same Present events is a consistency
  check, not ground truth. Paths and user names never appear; the external file is read once and nothing from it is stored.
- The external clock is never aligned with the session clock: only durations are compared.

Not validated: no real PresentMon or FrameView log has been read, and no real session has been compared. That needs the
elevated capture (B3 step 3) and the user's live-game runs with FrameView or PresentMon recording alongside.

## Defect found by the B4 real cross-check (fixed)
The reader identified a present by `PresentId` alone. Real PresentMon 2.6.1 output writes 0 on every row, so a whole raw
log collapsed into one present (0.017 s of 24 s) and the verdict was `not_comparable`; the duplicate-row filter keyed on the
same 0. A zero id is now ignored and the present-start time (`TimeInQPC` / `TimeInSeconds`) identifies the present.
Regression tests: `AZeroPresentIdOnEveryRowDoesNotMergeOrDropDistinctPresents`,
`DisplayInstancesStillCollapseByStartTimeWhenThePresentIdIsZero`; real check in `DiagnosticsRealTest.CappedRun...`.
