# B3.3 / B3.4: owned child processes and the PresentMon adapter

Date: 2026-12-22. Library: `ludoris_capture` (`src\capture\owned_process.*`, `src\capture\presentmon\*`). Tests: `tests\capture\owned_process_test.cpp`, `tests\capture\presentmon\*`.

## What was built

| Area | Files | Notes |
|---|---|---|
| B3.3 owned process | `owned_process.{h,cpp}` | `CreateProcessW` (or `CreateProcessAsUserW` with a caller-supplied primary token), full `lpApplicationName`, `STARTUPINFOEXW` with `PROC_THREAD_ATTRIBUTE_HANDLE_LIST` = {NUL stdin, stdout pipe, stderr pipe}, flags `CREATE_NO_WINDOW\|CREATE_SUSPENDED\|CREATE_NEW_PROCESS_GROUP\|CREATE_UNICODE_ENVIRONMENT`, Job Object (`KILL_ON_JOB_CLOSE\|DIE_ON_UNHANDLED_EXCEPTION`) assigned before resume. stdout is an anonymous pipe (narrow text); stderr is drained by a thread into a 64 KiB ring. `CommandLineToArgvW`-compatible quoting. The game is never put in a job (documented in the header). |
| Field map | `presentmon/field_map.*` | Header-name matching (case-insensitive, BOM-tolerant) for the default 2.6.1 header, `--v2_metrics` and `--v1_metrics`. Missing or unrecognized required columns give `schema_mismatch` naming the columns. |
| CSV reader | `presentmon/csv_stream.*` | Incremental record parser: partial reads, CRLF/LF, quoted fields (commas, `""`, line breaks), blank lines, oversized-record guard, UTF-16 detection, truncated tail discarded and counted. Cell parsers for `NA`/blank/number. |
| Normalizer | `presentmon/frame_normalizer.*` | Rows to `FrameSample` in `app_frame`, `app_present`, `displayed`; display-instance collapse by (swap chain, PresentId); exact duplicates dropped and counted; drop detection; zero-as-missing; QPC regression events; foreign-process rows skipped. `PresentMonCsvIngest` = bytes in, frames out (also the replay path). |
| Stream registry | `presentmon/stream_registry.*` | Sustained presents in the newest 10 s window; `recommend()` returns Recommended / Ambiguous (top two within 20%) / Insufficient / NoStreams; `select()`; never sums; JSON summary. |
| ETW control | `presentmon/etw_control.*` | `stopEtwSession(name)` (`ControlTraceW` STOP), `listEtwSessions(prefix)` (`QueryAllTracesW`), `etwSessionExists`. Only our own `Ludoris-PM-*` names are ever stopped. |
| Session | `presentmon/presentmon_session.*` | Pinned argument vector, `beforeStart(sessionName)` hook, startup grace with exit-code mapping, reader thread, graceful / forced stop, stats, stream registry. |
| Probe | `presentmon/presentmon_probe.*` | `probePresentMon()`: reuses the inventory's hash + Authenticode verification and token facts; adds "can start a session" (rights + free ETW slot) and lists leftover `Ludoris-PM-*` sessions. Never starts anything. |

## Behaviour decisions worth knowing

- Durations that are zero, negative or not finite are not frame times: no sample, counted in `invalid_durations`.
- CPU/GPU busy/wait: `NA`/blank give `nullopt`; a `0` gives `nullopt` when `MsBetweenAppStart` is 0 or NA (counted in `zero_as_missing`); a 0 beside a valid frame time is a measured 0. These optional fields are attached to both app-domain samples of a present (`app_frame`, `app_present`); the displayed domain carries none.
- All timestamps are the row's `TimeInQPC` (present start), converted by the session clock; the displayed domain is not re-timed to the display instant.
- `PresentId` is required in the default layout (it comes from `--write_display_metadata`). v1/v2 layouts without it use a row sequence and cannot collapse display instances.
- A cut-off last row at end of stream is discarded and counted, never parsed.
- Startup: PresentMon reports a failed trace start by exiting within a moment (exit 6). `start()` watches for that for `startupGrace` (default 1.5 s) and returns the mapped error. It returns early when the named ETW session is seen.
- Exit 6 maps to `rights_denied` when stderr says access denied, `session_conflict` when it says the session already exists, otherwise `provider_failure`. Exit 1 maps to `invalid_argument`; everything else to `provider_failure`.
- Verified on this host: through a pipe PresentMon writes stderr and stdout as narrow text (the denial message matches `findstr` through a pipe; to a file it is UTF-16). The decoder handles both.

## Commands run and actual results (2026-12-22)

Own build directories (not the lead's): `cmake --preset x64-debug -B out/build/pm-debug`, `cmake --preset x64-release -B out/build/pm-release`.

```
cmake --build out/build/pm-debug   --target ludoris_capture_tests ludoris_capture_real_tests   (clean, /W4 /WX)
cmake --build out/build/pm-release --target ludoris_capture_tests ludoris_capture_real_tests   (clean, /W4 /WX)
ctest --test-dir out/build/pm-debug   -L ^capture$ -R "OwnedProcess|ByteRing|DecodeProcess|FieldMap|Csv|NormalizerReplay|StreamRegistry|PresentMon"   -> 84/84 passed
ctest --test-dir out/build/pm-release -L ^capture$ -R (same)                                                                                             -> 84/84 passed
ctest --test-dir out/build/pm-debug   -L capture_real   -> 5 passed, 4 skipped (need tracing rights), 0 failed
ctest --test-dir out/build/pm-release -L capture_real   -> 5 passed, 4 skipped, 0 failed
```

The release session tests were repeated 8 times and the debug ones 3 times with no failure after one event-ordering race in `PresentMonSession` was fixed (events are now emitted before the Failed/Stopped state becomes visible).

Unit and replay tests (all label `capture`): argv quoting round trip against `CommandLineToArgvW` (19 cases, alone and all together), ring buffer cap, 64 KiB stderr cap against a real 250 KB stderr producer, exit codes, wait timeout and terminate, job kill when the owner is destroyed (a grandchild process dies), `killJob`, handle-list isolation (a share-mode-0 inheritable handle is not inherited), pump, v1/v2/default field maps, missing and unknown columns, `NA`/blank, duplicates, equal durations kept, out-of-order QPC, zero-as-missing, multi-stream input, stream ambiguity at the 20% boundary, drop detection, one-byte-at-a-time streaming equal to whole-buffer parsing (for 1, 3, 17 and 4096 byte pieces), a 20,000-row flood through the pipe with no loss, session pipeline against a self-owned cmd.exe helper, exit-code mapping through `start()`, schema mismatch terminating the helper, forced-stop fallback, raw CSV retention, probe with injected token facts, tampered-binary refusal.

Real tests runnable now (label `capture_real`, pass without rights): `--help` and an unknown option exit with code 1 from the pinned, hash-verified binary; a real PresentMon start against this test process exits 6 and is mapped to `rights_denied`, `beforeStart` saw the session name, no frames, no `Ludoris-PM-*` session in `QueryAllTracesW` and none in `logman query -ets`; the probe starts nothing; a CreateProcessAsUserW restricted token (Administrators and Performance Log Users deny-only, all privileges removed) gives exit 6 and `rights_denied`.

`tools\check-placeholders.ps1` reports one hit, in `src\capture\process_watcher.h:30` (the lead's file, the word "fake" in a comment). Nothing in `owned_process.*` or `presentmon\*` matches the pattern.

## NOT yet validated (needs the one-time rights setup)

- No real frames have been captured. The default 2.6.1 header, the `--v2_metrics` and `--v1_metrics` headers and the row semantics (display instances, `NA`, zero-as-missing) follow the plan's source-verified facts and the documented column names; every fixture is synthetic. B3 still has to compare the default header with a real capture, and the v1/v2 layouts are unverified against real output.
- Graceful stop (`ControlTraceW` on our own session, PresentMon drains and exits 0) and its latency have NOT been measured: starting a session is denied on this host. The 10 s default is the plan's number, unmeasured.
- Forced fallback with the real PresentMon, killing the real PresentMon (provider failure), and "no leftover session" after a real session are written as `PresentMonRightsTest.*` in `tests\capture\presentmon\presentmon_rights_real_test.cpp` and skip with the reason while `frames.presentmon` is denied. The forced-stop and provider-exit logic is exercised against self-owned cmd.exe helpers only.
- The "can start" probe is tested with injected token facts and on this host (denied); the "rights exist" branch has not run for real.
- The 4 s idle drop of a swap chain, frame-generation swap chains and `PresentMon` behaviour with a real game were not exercised (the user tests real games).
