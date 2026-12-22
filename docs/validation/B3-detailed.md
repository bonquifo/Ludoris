# B3.9: opt-in detailed ETW trace (session kind `detailed`)

Status: implemented and unit/replay tested. **Not validated against live ETW with rights**: this account is neither elevated nor a
Performance Log Users member, so every real trace session is denied (recorded below). The rights-gated tests are written and skip
with a message until the one elevated run (see "What could not be validated").

## What was built

`src\capture\etw\` (all picked up by the recursive glob of `ludoris_capture`; no CMake change was needed, `tdh` and `advapi32` were already linked):

| File | Role |
|---|---|
| `detailed_trace_provider.{h,cpp}` | `DetailedTraceProvider final : ICaptureProvider` (`name()` = `detailed_etw`). Tier selection from the token, per-tier outcome recording, consumer threads, flusher, stop/cleanup. Also `planTiers()`, `metricStatusForWin32()`, `detailSessionName()`, `kernelSessionName()`. |
| `etw_api.{h,cpp}` | `IEtwApi`: the thin Win32 surface (`StartTraceW`, `TraceSetInformation`, `EnableTraceEx2`, `ControlTraceW` QUERY/STOP, `OpenTraceW`, `ProcessTrace`, `CloseTrace`, privilege enable, own-process thread snapshot, session listing) plus the real implementation. Every call returns the exact Win32 code and the system message. |
| `etw_decoder.{h,cpp}` | `EtwDecoder`: TDH decoding, schema cache keyed by (provider, event id or opcode, version, classic/pointer size), cached as fixed byte offsets. Copies only the few integers needed; the record is never retained. One decoder per consumer thread. |
| `etw_schema_probe.{h,cpp}` | `probeManifestProvider`, `probeClassicEvent`, `verifyChosenEvents`: runtime TDH schema reads (no rights, no trace) used to choose and to re-verify the events below. |
| `etw_aggregator.{h,cpp}`, `etw_events.h` | `EtwAggregator`: pure, replay-testable aggregation (no OS calls). |

Tests (`tests\capture\etw\`): `etw_aggregator_test.cpp`, `etw_decoder_test.cpp`, `detailed_trace_provider_test.cpp` (label `capture`);
`detailed_trace_norights_real_test.cpp`, `detailed_trace_rights_real_test.cpp` (label `capture_real`); `etw_test_support.h` holds the
synthetic record builders, the recording sink, `ScriptedEtwApi` (the scripted ETW double, tests only) and `CountingEtwApi`.

## Tier model (MASTER_PLAN 3.4c, B3.9)

The token decides which tiers are attempted (`queryTokenFacts()`); nothing is ever elevated, prompted, joined, installed or retried.

| Tier | Session | Attempted when | Content |
|---|---|---|---|
| U | `Ludoris-Detail-<sessionId>`, real-time, manifest providers | always | file I/O, disk I/O, thread map, working-set swaps |
| K | `Ludoris-Kernel-<sessionId>`, real-time + `EVENT_TRACE_SYSTEM_LOGGER_MODE` | token elevated | per-thread CPU, ready time, waits, hard faults, and kernel file/disk I/O |
| P | adds `EVENT_TRACE_FLAG_PROFILE` to the running Tier K session | elevated and `SeSystemProfilePrivilege` present (enabled with `AdjustTokenPrivileges` on our own token) | CPU samples |

* A tier that cannot start is recorded and not retried; `start()` returns Ok when at least one tier works. When none works it returns
  `rights_denied` (any `ERROR_ACCESS_DENIED`/`ERROR_PRIVILEGE_NOT_HELD`), else `unsupported`, else `provider_failure`; the per-tier JSON is the
  error's technical detail.
* Tier P failing (for example privilege not held) leaves Tier K running.
* Names are exactly `Ludoris-Detail-<id>` and `Ludoris-Kernel-<id>`. Only those names are ever stopped; `ERROR_WMI_INSTANCE_NOT_FOUND` (4201) on STOP is treated as "already gone".
* I/O source policy: when Tier K runs, kernel file/disk events feed the I/O metrics and the Tier U copy is only a cross-check
  (`ioFromManifest` vs `ioFromKernel` in the stop report), so nothing is double counted. Without Tier K, Tier U feeds them.
* `DetailedTraceOptions::attemptKernelTiersRegardlessOfToken` (default false) exists only so validation can record the exact Tier K/P error under a token that cannot do it.
* `DetailedTraceOptions::disclosureAccepted` must be true, otherwise `start()` returns `invalid_argument` without touching ETW. The lead enforces `CaptureScopes::acceptedSystemTraceDisclosure` in preflight and passes it here.

## Chosen providers, keywords and events

Chosen by reading the schemas of this OS build (Windows 11 build 26300) with `TdhEnumerateManifestProviderEvents` /
`TdhGetManifestEventInformation` (manifest providers) and `TdhGetEventInformation` on header-only records (classic kernel classes).
`verifyChosenEvents()` repeats the check at runtime; the unit test `EtwSchemaProbeTest.ChosenEventsExistWithTheirRequiredPropertiesOnThisOs` passes.
`logman query providers` shows all four providers registered.

### Tier U: manifest providers, `EnableTraceEx2`, level 4 (informational)

| Provider | GUID | MatchAnyKeyword | PID filter | Events decoded |
|---|---|---|---|---|
| Microsoft-Windows-Kernel-File | `EDD08927-9CC4-4E65-B970-C2560FB5C289` | `0x300` (READ `0x100` \| WRITE `0x200`) | `EVENT_FILTER_TYPE_PID` = target pid (if the provider rejects it with 87/50/1 the enable is repeated without it and the rejection is recorded; the callback filters anyway) | id 15 Read, id 16 Write. v1: `ByteOffset Irp FileObject FileKey IssuingThreadId IOSize IOFlags ExtraFlags`; v0 names the thread `ThreadId` (pointer-sized). Header ProcessId = issuing process. Used: thread, `IOSize`, `FileObject`, `Irp`. File names are never requested (no NameCreate/Create keywords). |
| Microsoft-Windows-Kernel-Disk | `C7BDE69A-E1E0-4177-B6EF-283AD1525271` | `0x8000000000000000` (the provider defines only its Analytic keyword) | none (disk completions run in arbitrary process contexts, a PID filter would drop them) | id 10 DiskRead, id 11 DiskWrite (v0: `DiskNumber IrpFlags TransferSize Reserved ByteOffset FileObject IORequestPacket HighResResponseTime`). id 14 (flush) is received but ignored. **No issuing thread or process in the payload.** |
| Microsoft-Windows-Kernel-Process | `22FB2CD6-0E7B-422B-A0C7-2FAD1FD0E716` | `0x30` (PROCESS `0x10` \| THREAD `0x20`) | none (thread start events are raised in the creator's context) | id 3 ThreadStart, id 4 ThreadStop (`ProcessID ThreadID ...`), id 2 ProcessStop (`ProcessID`). The manifest has **no thread rundown event** (only `ProcessRundown` id 15), so existing threads come from a Toolhelp snapshot of the target taken after the providers are enabled, plus thread starts and the thread ids seen on the target's file events. |
| Microsoft-Windows-Kernel-Memory | `D1D93EF7-E1F2-4F45-9943-03D245FE6C00` | `0x80` (WS_SWAP) | none | id 5 WorkingSetOutSwap/Stop (`ProcessId Status PagesProcessed`). Its other events (MEMINFO, MDL allocations) are system-wide and not enabled. **There are no per-process hard-fault events in any manifest provider**, so `etw.process.hard_faults` exists only with Tier K. |

Disk attribution in Tier U is best effort: a Kernel-Disk completion is counted for the target when its `FileObject` or `IORequestPacket` matches a recent target Kernel-File Read/Write (bounded caches, 4096 entries each). Per-thread disk totals therefore exist only for Tier K events (`IssuingThreadId`, DiskIo v3).

### Tier K/P: classic kernel events (system logger session)

Flags (`TraceSetInformation(TraceSystemTraceEnableFlagsInfo)`, group mask 0): `CSWITCH | DISPATCHER | THREAD | PROCESS | DISK_IO | DISK_IO_INIT | FILE_IO | FILE_IO_INIT | MEMORY_HARD_FAULTS`; Tier P adds `PROFILE`.

| Class | GUID | Opcode (versions seen by TDH) | Fields used |
|---|---|---|---|
| Thread | `3D6FA8D1-FE05-11D0-9DDA-00C04FD7BA7C` | 36 CSwitch (v2-4), 50 ReadyThread (v2), 1/3 Start/DCStart, 2/4 End/DCEnd (v2-4) | `NewThreadId`, `OldThreadId`, `OldThreadState` (+ `BufferContext.ProcessorIndex` for the cpu); `TThreadId`; `ProcessId`+`TThreadId` |
| Process | `3D6FA8D0-FE05-11D0-9DDA-00C04FD7BA7C` | 2 End, 4 DCEnd | `ProcessId` |
| DiskIo | `3D6FA8D4-FE05-11D0-9DDA-00C04FD7BA7C` | 10 Read, 11 Write (v2: no thread; v3: `IssuingThreadId`) | `TransferSize`, `HighResResponseTime`, `FileObject`, `Irp`, `IssuingThreadId` |
| FileIo | `90CBDC39-4A3E-11D1-84F4-0000F80464E3` | 67 Read, 68 Write (v2/v3) | `IoSize`, `FileObject`, `IrpPtr`, `TTID`; issuing process = header ProcessId |
| PageFault | `3D6FA8D3-FE05-11D0-9DDA-00C04FD7BA7C` | 32 HardFault (v2) | `TThreadId`, `ByteCount` |
| PerfInfo | `CE1DBFB4-137E-4DA6-87B0-3F59AA102CBC` | 46 SampledProfile (v2) | `ThreadId` |

TDH resolves every one of these from the OS with no trace running (`verifyChosenEvents`), so the layouts in the replay fixtures are the TDH-reported ones. Schemas are read once per
(provider, event id/opcode, version, pointer size) and cached as byte offsets; a missing required property is reported once as an `etw_schema_mismatch` event and that event type is then skipped (never guessed).
First-use TDH cost on this host is roughly 40-130 ms per new classic schema (debug build); it happens once per schema on the consumer thread.

## Consumer, filtering and aggregation

* `OpenTraceW` + `ProcessTrace`, one thread per session, `PROCESS_TRACE_MODE_REAL_TIME | EVENT_RECORD | RAW_TIMESTAMP`, sessions created with `Wnode.ClientContext = 1` (QPC), so `EventHeader.TimeStamp` is a raw QPC tick and is converted to session elapsed ns with `ctx.clock->toElapsed()`.
* Privacy: the decoder copies a handful of integers; the aggregator keeps only target-process state (target thread ids, per-bin sums, bounded file-object/IRP caches). Events of any other process are counted (`eventsDroppedNotTarget`) and dropped at once; no event, name or payload of another process is retained, stored or logged. Raw events are not retained at all.
* TID to PID: only the **target's** thread ids are kept. A thread start for another pid on a known target tid removes it (TID reuse); thread end removes it.
* Bounds: open bins 4096, tracked threads 4096, per-cpu states 1024, file-object/IRP caches 4096 each, pending rows 200000; overflow drops and counts. The reporting totals are in the stop report (`aggregator`).
* Bins are 10 ms. A bin is finalized once the watermark is `reorderSlackNs` (500 ms) past it; the flusher moves the watermark to `now - deliveryAllowance` (2 s, ETW flushes its buffers about once a second). Running CPU/ready intervals are cut at the boundary and carried on (no double counting). Events older than the finalized horizon are counted (`eventsLate`) and dropped.
* Rows go to `ctx.sink->onSensor` from a flusher thread every 250 ms in batches of 2000 (yielding between batches). The trace stops itself after `maxDuration` (120 s default; the capture goes on), and a hard budget of 400000 rows per trace drops the rest and reports `etw_row_budget_exhausted`.

### Output channels (source `etw`)

Per 10 ms bin, only for non-empty bins (in a bin of an available family a missing row means "no activity observed"); interval = the bin:

| metricId | scope / entity | unit | tier |
|---|---|---|---|
| `etw.thread.cpu_ms`, `etw.thread.ready_ms`, `etw.thread.wait_count` | thread `tid:<n>` | ms / ms / count | K |
| `etw.thread.cpu_samples` | thread | samples | P |
| `etw.process.cpu_ms`, `.ready_ms`, `.wait_count` | process `pid:<n>` | ms, ms, count | K |
| `etw.process.cpu_samples` | process | samples | P |
| `etw.process.disk_read_bytes`, `.disk_write_bytes`, `.disk_read_latency_ms` (mean `HighResResponseTime` of reads in the bin) | process | bytes, bytes, ms | U or K |
| `etw.process.file_io_ops`, `.file_read_bytes`, `.file_write_bytes` | process | count, bytes, bytes | U or K |
| `etw.process.hard_faults`, `.hard_fault_bytes` | process | count, bytes | K |
| `etw.process.ws_swap_out_pages` | process | pages | U (Kernel-Memory) |

Totals at stop (interval = whole trace): `etw.process.total.<name>` for every available family (a true zero is emitted for an available family), and per-thread `etw.thread.total.{cpu_ms,ready_ms,wait_count,file_io_ops,disk_read_bytes (K only),hard_faults,cpu_samples}`.

**Caps:** per-thread rows (per bin, and the per-thread totals) are limited to the **top 64 threads** by running CPU total (ties: ready total, then lower tid; the totals also tie-break on file ops for a Tier U only run). Process rows and totals always include every target thread. Wait count = context switches out with old state Waiting; ready time = from `ReadyThread` (or from a preemption, old state Ready/DeferredReady) until the thread is next scheduled; CPU time is closed per cpu so a thread migrating between cpus has one timeline.

**Missing tiers are explicit.** At start, for every metric of a family no running tier feeds, exactly one non-ok `SensorSample` is emitted (`status` Denied/Unsupported/NotCollected, **no value**, `reason` with the exact failing call, interval start = end = start of trace, entity `pid:<n>`): the scheduler/hard-fault families say `needs elevated detailed trace (Tier K): ...`, `etw.cpu_sampling` (and `etw.process.cpu_samples`) is Unsupported without Tier P, file/disk families name the Tier U provider that is missing. `etw.cpu_sampling` is a marker only; with Tier P its data is the `cpu_samples` rows.
Status mapping: 5/1314/1300 Denied; 1/50/120/1168/1058 Unsupported; anything else NotCollected.

## Stop

`stop()` (also the destructor, a failed start, and the duration limit) always: stops the flusher, `ControlTraceW(QUERY)` per session (lost events and buffers), `ControlTraceW(STOP)` by our own names, waits for `ProcessTrace` to return (if it does not within `consumerJoinTimeout` it calls `CloseTrace` and waits again), joins the consumer threads, closes the trace handles, finalizes the aggregator and emits the last rows and totals, then lists `Ludoris-Detail-*` / `Ludoris-Kernel-*` and records (and stops by our own name) anything of ours still running as `etw_session_leftover` (a bug). `ProviderStopReport.detail`: `lostEvents`, `buffersLost`, `realTimeBuffersLost`, `eventsProcessed`, per-session `sessions`, `aggregator` (including the Tier U vs Tier K I/O cross-check), `decoders`, `cleanup`, `tiers`; `released` lists the stopped session names and threads. Events: `detailed_trace_tiers`, `etw_events_lost`, `etw_schema_mismatch`, `etw_row_budget_exhausted`, `detailed_trace_duration_limit`, `etw_session_leftover`.

## Commands run and results

Own build dirs (the shared tree is edited concurrently by other agents): `cmake --preset x64-debug -B out/build/etw-debug`, `cmake --preset x64-release -B out/build/etw-release`.

| Command | Result |
|---|---|
| `cmake --build out/build/etw-debug --target ludoris_capture_tests ludoris_capture_real_tests` | clean (/W4 /WX) |
| `ctest --test-dir out/build/etw-debug -L "^capture$" -R Etw` | **62 / 62 passed** (22 aggregator, 1 GUID, 9 decoder, 3 schema probe, 27 provider/plan/status) |
| `ctest --test-dir out/build/etw-debug -L capture_real -R Etw` | **4 passed, 5 skipped** (the 5 rights-gated tests skip with the message `Tier U needs Performance Log Users membership or elevation (queryTokenFacts: elevated=false, PerformanceLogUsers=false)` / `Tier K needs an elevated terminal`) |
| same two commands on `out/build/etw-release` | 62 / 62 passed; 4 passed, 5 skipped |
| `ludoris_capture_tests.exe` (whole suite, debug) | 256 / 256 passed (includes other agents' tests at that moment) |
| `powershell -File tools\check-placeholders.ps1` | `check-placeholders: OK` |
| `logman query -ets` after the real tests | no `Ludoris-*` session |

### Observed under this token (non-elevated, not a Performance Log Users member)

`EtwNoRightsRealTest` (real `StartTraceW`, target = the test process):

* Tier U: `StartTraceW Ludoris-Detail-<id>` returned **5 (`ERROR_ACCESS_DENIED`), text `Access is denied.`**; `start()` returned `rights_denied`; exactly one `StartTraceW`, no `OpenTraceW`, no `ControlTraceW`; Tier K not attempted ("the process token is not elevated"); no session left (`QueryAllTraces` shows none named `Ludoris-*`, and every session that existed before still exists); `stop()` after the failed start is safe and idempotent.
* Forced Tier K attempt (`attemptKernelTiersRegardlessOfToken`): `StartTraceW Ludoris-Kernel-<id> (EVENT_TRACE_SYSTEM_LOGGER_MODE)` returned **5, `Access is denied.`**, exactly once (no retry); Tier P then not attempted (needs a running Tier K).

Raw JSON as printed by the test:
`{"K":{"attempted":false,"reason":"the process token is not elevated (kernel flags need Administrator); Ludoris never elevates",...},"P":{"attempted":false,"reason":"needs Tier K (an elevated token) and SeSystemProfilePrivilege; Ludoris never elevates",...},"U":{"attempted":true,"stages":[{"stage":"StartTraceW","target":"Ludoris-Detail-<id>","text":"Access is denied.","win32":5}],"started":false}}`

## What could not be validated without rights

Everything that needs a live session: `EnableTraceEx2` per provider (keyword masks, whether Kernel-File accepts the PID filter, whether `0x8000000000000000` is the right mask for the Analytic-only Kernel-Disk), `OpenTraceW`/`ProcessTrace` delivering the records, real raw-timestamp conversion, the Tier U disk attribution by file object, the `HighResResponseTime` unit (assumed 100 ns, `DetailedTraceOptions::responseTimeTickNs`; the QPC frequency on this host is also 10 MHz), the lost-event counters, the kernel flags through `TraceSetInformation(TraceSystemTraceEnableFlagsInfo)` in an `EVENT_TRACE_SYSTEM_LOGGER_MODE` session, classic event delivery from that session, `AdjustTokenPrivileges` + the PROFILE flag, and the end-to-end accuracy of per-thread CPU/ready time. The replay and scripted tests prove the logic given records with TDH-reported layouts; they cannot prove ETW delivers them.

### Tests to run after the elevated setup

From the repo root, in the elevated terminal the user opens (after the user is also in Performance Log Users and has signed in again, the non-elevated run covers Tier U):

```
powershell -NoProfile -Command ". .\tools\dev-env.ps1 -Quiet; cmake --build out/build/etw-debug --target ludoris_capture_real_tests; ctest --test-dir out/build/etw-debug -L capture_real -R 'EtwRightsRealTest|EtwNoRightsRealTest' --output-on-failure"
```

* Non-elevated, Performance Log Users member: `EtwRightsRealTest.TierUAttributesKnownFileIoToTheTargetOnly` (64 MiB `FILE_FLAG_NO_BUFFERING` write + read from a worker thread: file read/write bytes within 100-110% of 64 MiB, disk read bytes within 90-130%, worker TID has its own file totals, nothing but our own pid/threads), `StartStopCyclesLeaveNoSessionAndReportLostEvents`, `ANonElevatedKernelTierIsDeniedWhileTierUKeepsWorking`. `EtwNoRightsRealTest.*` skip once the token has rights.
* Elevated: `TierKMeasuresPerThreadCpuOfABusyWorker` (worker burning CPU for 1500 ms: per-thread CPU within 75-120%, ready time sane, about 150 bins, CPU samples when Tier P starts), `TierKSeesHardFaultsOfAFreshMappedFile` (reports the hard fault count, only the pipeline is asserted), and `TierUAttributesKnownFileIoToTheTargetOnly` again (then also cross-checks the Tier U vs Tier K I/O totals).
* The tests print `[observed]` lines (tier JSON, stop report) to paste into `docs\validation\elevated-run.md`. If a Tier K/P call fails, the exact Win32 code and text are in the `tiers` JSON.

## Wiring (for the lead)

```cpp
#include "capture/etw/detailed_trace_provider.h"

// CaptureDeps::makeAuxProviders, for SessionKind::Detailed:
etw::DetailedTraceOptions o;
o.disclosureAccepted = request.scopes.acceptedSystemTraceDisclosure;   // preflight already refuses when false
// o.maxDuration (default 120 s), o.maxThreadRows (64), o.maxTotalRows (400000) are the documented caps.
providers.push_back(std::make_unique<etw::DetailedTraceProvider>(o));
```

`start(ctx)` needs `ctx.session`, `ctx.process.pid`, `ctx.clock`, `ctx.sink`; `ctx.onFailure` is called with `provider_failure` if a consumer ends on its own. A failed `start()` is a tier-level failure for the detailed provider only: the baseline providers are independent, so the lead decides whether a `detailed` request fails or degrades (an error with `rights_denied` carries the tier JSON). `versions()` returns the configuration, the chosen events and the tier outcomes for the session record; `provider.tiers()` returns the per-tier JSON.
