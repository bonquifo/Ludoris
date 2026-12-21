# Local data model, retention and interchange

Requirement DB1. SQLite migrations, stable IDs, foreign keys, transactional writes and local-only storage. Suggested locations under %LOCALAPPDATA%\Ludoris (config/db, sessions, artwork/cache, logs). Explicit portable CLI --data-dir for test sandbox only or user-chosen location. Never write game directories or change their settings. Use a single app instance or coordinated DB locking. Persist schema and algorithm versions, use parameterized SQL, WAL/busy timeout if tested, and a short single-writer transaction strategy. Integrity check migrations and interruption recovery.

## Logical schema (implement equivalent normalized SQL, types and indexes)

| Table | Columns / relationships |
|---|---|
| schema_migrations | version PK, applied_utc, checksum |
| preferences | key PK, validated value_json, updated_utc; layout, collection limits, retention, redaction and startup defaults |
| games | id PK, display_name, selected_path nullable (consent), path_identity, remember_path, artwork_relpath, availability_status, created_utc, updated_utc |
| game_builds | id PK, game_id FK, sha256, file_size, modified_utc, file_version, architecture, optional user build label, inspection revision; index game_id+hash |
| hardware_snapshots | id PK, captured_utc, os_build, cpu_json, ram_json, storage_json, display_json, gpu_list_json, driver versions, source/capabilities; immutable |
| inspections | id PK, build_id FK, started/completed_utc, status, inspector version, capabilities_json |
| inspection_evidence | id PK, inspection_id FK, subsystem, file/offset/RVA metadata, source, observed value/status, rule/version, explanation |
| sessions | id PK, game_id/build_id/hardware_snapshot_id FKs, origin (local/imported), state, start/end UTC, verified PID/creation, adapter ID, conditions_json, capture_profile_json, provider versions, clock metadata, active_duration, counts/loss, stop_reason, completeness, schema version |
| session_streams | id PK, session_id FK, process identity, swapchain key, domain, attribution evidence, frame-gen classification/status |
| frame_intervals | session_id + stream_id + seq PK, elapsed_ns, duration_ms, frame_type, display_result, nullable CPU/GPU timings, flags; index stream_id + elapsed_ns; or chunked normalized artifact with equivalent query contract |
| sensor_samples | session_id, channel_id, seq PK, start_ns/end_ns, scope, entity_id, metric, unit, nullable numeric value, status/reason, source; index session_id + channel_id + start_ns |
| events | id PK, session_id FK, kind, start_ns/end_ns, window, peak/value_json, quality; timeline index |
| artifacts | id PK, session_id nullable FK, owned relative path, kind, byte size, SHA-256, retention, creation UTC, status |
| summaries | id PK, session_id FK, stream/domain, selector/segment, algorithm_version, coverage/counts, metrics_json; unique key including domain+selector+version |
| evidence | id PK, session_id nullable FK, build/inspection references, channel/interval, statistic/source/status/quality; foreign key or validated typed references |
| findings | id PK, session_id FK, window, rule_id/version, classification, severity, confidence, alternatives_json, retest_json, evidence_links; link table finding_evidence with valid IDs |
| comparison_runs | id PK, baseline_session_id, target_session_id nullable, target_config/settings_json, comparison/version, differences, result_json |
| estimates | id PK, requested config/conditions, algorithm/config_version, status, interval type, estimate_json, n/validation, reasons_json; relation estimate_sources to matched and held-out sessions with roles |
| import_provenance | id PK, local session FK, format/version, optional source label, original artifact checksum, verified/unverified marker, imported UTC |
| operations | id PK, kind/status, created/finished UTC, structured error for recovery and user diagnostics |

Use integer timestamps, sizes and IDs/foreign keys as appropriate; nullable values distinguish missing from zero. Structured JSON columns for versioned complex metadata; validate/normalize enum and field constraints before insert. Ensure immutable snapshots aren't accidentally altered when user edits profile. Durable session IDs don't change if display name/path changes. Use explicit cascade/restrict policies (e.g., deleting profile may keep historical detached session summaries if user chose retention; design a separate archived profile identity or nullable FK with immutable copy). No orphaned references. Use foreign_keys enabled per connection. Paginate profile/session lists and timeline queries. Test index plans on large captures. Prefer batched inserts or chunked binary/CSV artifacts and min/max time buckets if DB writes materially increase overhead. Don't retain unlimited high-rate data.

## Lifecycle

- Preflight create pending record and unique owned session staging dir. Write bounded normalized streams and optional raw data to temp files (do not store unrelated processes). Finalize with transaction and atomic same-volume rename where appropriate. Keep an explicit staging/committed manifest and reconcile after crash (SQLite and filesystem rename are separate operations). Recovery never silently labels incomplete sessions completed.
- Default store summary + normalized bounded frame intervals, compact sensor timeline and evidence for review. Raw ETL/CSV retention off (ephemeral files may exist until normalization/finalization); delete only app-owned temp files after durable commit. Retention preference/space budget explicit. If detail unavailable after purge, preserve summary and show limited detail. No background deep inspection while recording.
- Stop/discard removes only that pending session's owned artifacts and metadata. Delete session/profile/cache/export history explicitly, preserving unrelated data. Use canonical resolved paths under owned root, reject links/junction traversal and untrusted paths. Purge safely when no capture active; never delete original EXE, mods, saves or arbitrary paths. Archive profile if retaining past reports. Confirm deletion counts.
- Diagnostics log no full binary contents, unneeded PID paths or user identifiers. Bound size/rotation. No automatic upload. Exports default to path and hardware serial/UUID redaction; include meaningful model IDs and opaque session IDs. User can opt into paths only explicitly for own exports.
- Export JSON with schema version, game identity/build/hash if user consents or redacted stable fingerprint, conditions, normalized metrics with units and provenance, report quality, findings/evidence, and estimates in separate object. Optional CSV normalized time-series and HTML standalone report. Escape all text and avoid spreadsheet formula injection in CSV. Import only expected supported version and bounded length, parse safely, validate units, counts, ranges, IDs, timestamps, unique identities and provenance; do not import executable code or arbitrary paths. Deduplicate by authenticated content hash (hash identifies file, not its truth); reject invalid records transactionally. Unknown imported authenticity remains labeled. Round-trip tests.

## Acceptance DB1
Fresh DB, migration from older fixture, rollback, crash recovery (including interrupted finalization), permission/read-only/disk-full, unique game identity, foreign key integrity, 64-bit QPC/time/bytes, Unicode, profile relocation, layout persistence, bounded storage, delete/discard safety, schema version and import/export redaction. CLI exercises actual persisted session and offline reopening. Store no sample game profiles or fictional measurements by default.
