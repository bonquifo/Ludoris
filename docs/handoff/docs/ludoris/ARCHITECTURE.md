# Architecture and service contracts

## Required technology direction

Build a Windows x64 C++20 application with MSVC and CMake presets. CTest drives automated tests. SQLite provides local persisted state. Use a vetted JSON and CSV library and a robust PE parser (library or bounded targeted parser with tests). Acquire dependencies using a pinned manifest/lock strategy such as vcpkg manifest mode with recorded baseline. Record each tool/library version, license and download source. No internet needed at runtime. Qt 6 Widgets is the suggested native shell; defer Qt target/UI creation until backend verification. If a suitable existing repo uses a different native stack, keep functional contracts and gates intact. Prefer OS facilities over privileged or intrusive dependencies.

### Project layout

    C:\Ludoris\
      CMakeLists.txt, CMakePresets.json, dependency manifest
      src\
        domain\           # DTOs, identities, settings, metric definitions
        storage\          # migrations and repositories
        inventory\        # hardware + capabilities
        inspection\       # executable evidence
        capture\          # orchestration, providers, normalization, spool
        analysis\         # metrics, timeline, diagnostics, prediction
        application\      # workflows shared by CLI and UI
        cli\              # headless entry
        desktop\          # Qt shell after the backend gate
      tests\              # unit, integration, fixtures, E2E, test renderer
      tools\              # build, run, packaging, validation scripts
      docs\               # user guide, technical docs, notices, limitations
      IMPLEMENTATION_STATUS.md

Backend domain, repositories, workflow and analysis algorithms must compile without Qt Widgets, browser/WebView, or display server. Expose an in-process C++ application-service facade shared by CLI and GUI. Use separate child process only for external collector/offline helper or if isolation is demonstrably useful. Keep DB ownership in one application process. The CLI is the executable integration-test harness; avoid a second backend implementation or a localhost HTTP server.

## Domain contracts

Use strongly typed IDs and units. Return Result<T> with structured Error (code, subsystem, concise user message, technical detail, retryability) and CancellationToken/stop_token for long operations. Use optional measured values with status (ok, unsupported, denied, not_collected, lost, invalid, ambiguous). Persist reason/source. Avoid sentinel zeros. All versioned persisted formats include schema version. IDs are stable generated UUIDs. Time series: elapsed session QPC converted to int64 nanoseconds, explicit interval start/end and clock provenance; UTC only for display and file/version timestamps. Durations units explicit; bytes are integer counts. Use blank/Unknown presentation for missing values.

| Domain object | Required properties |
|---|---|
| GameProfile | id, displayName, canonical selected path, selected file ID, consent/persist flag, missing status, optional locally chosen artwork, created/updated |
| GameBuild | gameId, executable content SHA-256, file version, size, modification time, architecture, inspected path, optional game build label, inspection revision |
| HardwareSnapshot | id, collected UTC, stable CPU/GPU/memory/storage/display descriptors, software/driver versions, adapter identities, metric statuses |
| TestConditions | route/scenario ID and notes, resolution width/height, preset, render scale, AA/upscaler mode, frame gen, RT/path tracing, cap, vsync, display refresh, warmup, selected time segment, source (manual/detected/unknown) |
| CaptureRequest | gameId, buildId, conditions, adapterId, preset, sample interval, arm/record limit, max spool bytes, retain raw, accepted scopes |
| CaptureStatus | sessionId, state, verified process identity, adapter attribution, elapsed, received/lost/dropped counts, capability statuses, stop reason; updates via events |
| FrameSample | session, process ID + creation time, swapchain/stream identity, provider sequence, frame type, QPC, elapsed ns, frame-time metric kind and duration, display outcome, optional CPU/GPU durations |
| SensorSample | session, interval start/end, source, scope (system/device/process/thread), metricId, entityId, units, value/status |
| Evidence | id, session/build, source + version, scope, location (file offset or time window/metric sample selector), observed value/status, method, confidence basis |
| Finding | ruleId/version, evidence IDs, classification, severity, confidence (categorical), alternatives, suggested test, affected window/coverage |
| SessionSummary | conditions, frame-domain and metric convention, eligible/excluded counts, active duration, avg FPS/percentiles, hitches, coverage/quality, findings |
| Estimate | target config + conditions, method/version, matched session IDs, n independent runs, estimate interval/type, holdout result, mismatch/rejection reason, status |
| CompareResult | baseline/candidate IDs or estimate, aligned measurement domain, differences, uncertainty, caveats, changes/deltas |

Use dedicated namespaces/types for recorded data, inferred findings and estimated scenarios. Do not permit an estimate to enter the measured-session table. Support future migration without breaking old reports.

## Service facade

Implement every operation with backend tests and CLI exercise before connecting widgets. Names are conceptual API names; variations are acceptable with equivalent semantics and documented mapping.

| Service | Operations |
|---|---|
| ProfileService | add(path,title,consent), list(query,sort,filters), get(id), update title/art, relocate(path), remove(id, retention choice), validate selected file |
| PreferenceService | load/save validated preferences and capture defaults; persist layout |
| HardwareService | snapshot(), listAdapters(), chooseAdapter(id), probeCapabilities(), explainUnavailable() |
| InspectionService | inspect(game, options, cancellation), fetch latest inspection/evidence, optional offline deep inspection, invalidate when executable changes |
| CaptureService | preflight(request), arm(request), status(), subscribe snapshots/events, stop(save summary or discard), cancel; state machine checks all transitions |
| SessionService | list(game/filter), get(id), metrics(id,domain/window), timeline(id,channels,range/resolution), evidence(id), delete(id), recover interrupted |
| DiagnosticService | analyze(sessionId, rule config), findings(id), explain finding, list retests; compare static/running facts only by proper build ID |
| ComparisonService | compare measured A/B, match candidate conditions, estimate(target), import/export portable capture summaries, list eligible local references |
| ReportService | export report as JSON/CSV/HTML with default path redaction, open/save location, schema version |
| MaintenanceService | enumerate local artifacts/usage, purge requested data, orphan recovery, check DB integrity |

Version/capability errors are first-class UI states. UI cannot call vendor hardware code, parse trace CSV, or perform SQL. It dispatches service operations, displays view models, cancels work and receives events. CLI tests the same code paths.

### Suggested CLI

    ludoris-cli doctor --json
    ludoris-cli games list|add|info|relocate|remove
    ludoris-cli hardware snapshot --json
    ludoris-cli inspect --game <id> [--deep]
    ludoris-cli capture --game <id> --adapter <id> --conditions <json>
    ludoris-cli sessions list|show|analyze|timeline|delete|export
    ludoris-cli compare --baseline <id> --candidate <id>
    ludoris-cli estimate --config <json> --conditions <json>
    ludoris-cli import --file <path>

Define syntax/help and predictable exit status (success, validation error, unavailable, I/O/collection error, canceled). Interactive CLI capture stops on Ctrl+C and cleans up; explicit discard flag/prompt; allow bounded duration. No mandatory Qt. Machine-readable output has consistent schema and no log pollution; status and hints to stderr.

## Concurrency and resource lifecycle

- A single orchestration owner serializes capture state transitions and access to capture runtime. Worker owns handles, temporary artifacts and child process; explicit orderly stop then join. Never stop a trace session or process you did not create.
- Use bounded producer/consumer queues. Preserve raw provider events only when requested; default normalized frame/timing summaries and compact selected-event evidence. Batch writes on an I/O worker, separate from callbacks. Cap sensor sampling, buffer size and flush frequency. Record queue overflow and trace drops. Avoid blocking frame provider on DB or UI. Distinguish an incomplete run in reports.
- Static inspection, analysis and exports are jobs with cancellation and bounded input sizes; no expensive processing while recording. One active capture at a time. Use QPC for timing. No busy loops. UI events are throttled to a few updates/second; tray icon changes on state transitions only. UI never becomes a high-rate chart renderer during play.
- Windows handles/files, COM, NVML and trace sessions are wrapped in RAII. Process ownership and cancellation must survive exceptions, missing privileges, provider crash, PID reuse, app exit, system suspend and disk-full scenarios. Use a Job Object if appropriate for owned helper lifetime; never put the game in that job. Close only owned resources.
- Treat all parsed binaries, imported sessions and strings as untrusted data. Bounded parsing, overflow checks, path canonicalization, safe child argument arrays without shell interpolation, SQL parameters, HTML escaping, migration rollback. Do not execute a selected binary as part of inspection.
