// Schema version 1 (DB1). Timestamps: INTEGER microseconds UTC. Elapsed: INTEGER nanoseconds. Sizes: INTEGER bytes.
// Missing measurements are NULL, never 0. JSON columns are validated with json_valid().
namespace ludoris::storage::migrations_sql {

extern const char* const kInitial0001;

const char* const kInitial0001 =
    R"SQL(
CREATE TABLE IF NOT EXISTS schema_migrations (
  version INTEGER PRIMARY KEY CHECK(version > 0),
  name TEXT NOT NULL,
  applied_utc INTEGER NOT NULL,
  checksum TEXT NOT NULL CHECK(length(checksum) = 64)
);

CREATE TABLE preferences (
  key TEXT PRIMARY KEY CHECK(length(key) BETWEEN 1 AND 128),
  value_json TEXT NOT NULL CHECK(json_valid(value_json)),
  updated_utc INTEGER NOT NULL
);

CREATE TABLE games (
  id TEXT PRIMARY KEY CHECK(length(id) = 36),
  display_name TEXT NOT NULL CHECK(length(display_name) BETWEEN 1 AND 256),
  selected_path TEXT,
  selected_file_id TEXT,
  path_identity TEXT NOT NULL CHECK(length(path_identity) = 64),
  remember_path INTEGER NOT NULL CHECK(remember_path IN (0,1)),
  artwork_relpath TEXT,
  availability_status TEXT NOT NULL CHECK(availability_status IN ('available','missing','path_not_saved','archived')),
  last_activity_utc INTEGER,
  created_utc INTEGER NOT NULL,
  updated_utc INTEGER NOT NULL,
  CHECK(selected_path IS NULL OR remember_path = 1)
);
CREATE UNIQUE INDEX ux_games_identity ON games(path_identity) WHERE availability_status <> 'archived';
CREATE INDEX ix_games_name ON games(display_name COLLATE NOCASE, id);
CREATE INDEX ix_games_activity ON games(last_activity_utc, id);

CREATE TABLE game_builds (
  id TEXT PRIMARY KEY,
  game_id TEXT NOT NULL REFERENCES games(id) ON DELETE CASCADE,
  sha256 TEXT CHECK(sha256 IS NULL OR length(sha256) = 64),   -- NULL = the executable was not hashed
  file_size INTEGER NOT NULL CHECK(file_size >= 0),
  modified_utc INTEGER NOT NULL,
  file_version TEXT,
  architecture TEXT CHECK(architecture IS NULL OR architecture IN ('x64','x86','arm64','other')),
  inspected_path TEXT,
  build_label TEXT,
  inspection_revision INTEGER NOT NULL DEFAULT 0,
  created_utc INTEGER NOT NULL
);
CREATE INDEX ix_builds_game_hash ON game_builds(game_id, sha256);

CREATE TABLE hardware_snapshots (
  id TEXT PRIMARY KEY,
  captured_utc INTEGER NOT NULL,
  os_build TEXT,
  cpu_json TEXT NOT NULL CHECK(json_valid(cpu_json)),
  ram_json TEXT NOT NULL CHECK(json_valid(ram_json)),
  storage_json TEXT NOT NULL CHECK(json_valid(storage_json)),
  display_json TEXT NOT NULL CHECK(json_valid(display_json)),
  gpu_list_json TEXT NOT NULL CHECK(json_valid(gpu_list_json)),
  driver_versions_json TEXT NOT NULL CHECK(json_valid(driver_versions_json)),
  sources_json TEXT NOT NULL CHECK(json_valid(sources_json)),
  capabilities_json TEXT NOT NULL CHECK(json_valid(capabilities_json)),
  schema_version INTEGER NOT NULL DEFAULT 1
);
CREATE INDEX ix_snapshots_captured ON hardware_snapshots(captured_utc, id);
CREATE TRIGGER trg_snapshots_immutable BEFORE UPDATE ON hardware_snapshots
BEGIN SELECT RAISE(ABORT, 'hardware_snapshots rows are immutable'); END;

CREATE TABLE inspections (
  id TEXT PRIMARY KEY,
  build_id TEXT NOT NULL REFERENCES game_builds(id) ON DELETE CASCADE,
  started_utc INTEGER NOT NULL,
  completed_utc INTEGER,
  status TEXT NOT NULL CHECK(status IN ('running','completed','partial','failed','canceled','deferred')),
  historical INTEGER NOT NULL DEFAULT 0 CHECK(historical IN (0,1)),
  inspector_version TEXT NOT NULL,
  capabilities_json TEXT NOT NULL DEFAULT '{}' CHECK(json_valid(capabilities_json))
);
CREATE INDEX ix_inspections_build ON inspections(build_id, started_utc);

CREATE TABLE inspection_evidence (
  id TEXT PRIMARY KEY,
  inspection_id TEXT NOT NULL REFERENCES inspections(id) ON DELETE CASCADE,
  subsystem TEXT NOT NULL,
  module_name TEXT,
  file_relpath TEXT,
  pe_field TEXT,
  file_offset INTEGER,
  rva INTEGER,
  source TEXT NOT NULL,
  strength TEXT NOT NULL CHECK(strength IN ('strong','weak','none')),
  observed_value TEXT,
  status TEXT NOT NULL CHECK(status IN ('ok','unsupported','denied','not_collected','lost','invalid','ambiguous')),
  rule_id TEXT NOT NULL,
  rule_version TEXT NOT NULL,
  conclusion TEXT NOT NULL,
  explanation TEXT NOT NULL
);
CREATE INDEX ix_inspection_evidence ON inspection_evidence(inspection_id, subsystem);

CREATE TABLE sessions (
  sid INTEGER PRIMARY KEY AUTOINCREMENT,
  id TEXT NOT NULL UNIQUE CHECK(length(id) = 36),
  game_id TEXT NOT NULL REFERENCES games(id) ON DELETE RESTRICT,
  build_id TEXT REFERENCES game_builds(id) ON DELETE RESTRICT,
  hardware_snapshot_id TEXT REFERENCES hardware_snapshots(id) ON DELETE RESTRICT,
  origin TEXT NOT NULL CHECK(origin IN ('local','imported')),
  kind TEXT NOT NULL CHECK(kind IN ('baseline','detailed')),
  state TEXT NOT NULL CHECK(state IN ('preflight','armed','recording','stopping','finalizing','completed','canceled','discarded','failed','interrupted')),
  start_utc INTEGER,
  end_utc INTEGER,
  target_pid INTEGER,
  target_creation_filetime INTEGER,
  adapter_key TEXT,
  conditions_json TEXT NOT NULL DEFAULT '{}' CHECK(json_valid(conditions_json)),
  capture_profile_json TEXT NOT NULL DEFAULT '{}' CHECK(json_valid(capture_profile_json)),
  provider_versions_json TEXT NOT NULL DEFAULT '{}' CHECK(json_valid(provider_versions_json)),
  clock_json TEXT NOT NULL DEFAULT '{}' CHECK(json_valid(clock_json)),
  active_duration_ns INTEGER CHECK(active_duration_ns IS NULL OR active_duration_ns >= 0),
  frames_received INTEGER CHECK(frames_received IS NULL OR frames_received >= 0),
  frames_lost INTEGER CHECK(frames_lost IS NULL OR frames_lost >= 0),
  frames_dropped INTEGER CHECK(frames_dropped IS NULL OR frames_dropped >= 0),
  stop_reason TEXT NOT NULL DEFAULT 'none',
  completeness TEXT NOT NULL DEFAULT 'unknown' CHECK(completeness IN ('unknown','complete','partial','limited')),
  owner_pid INTEGER,
  owner_creation_filetime INTEGER,
  label TEXT,
  schema_version INTEGER NOT NULL DEFAULT 1,
  created_utc INTEGER NOT NULL,
  updated_utc INTEGER NOT NULL
);
CREATE INDEX ix_sessions_game ON sessions(game_id, start_utc, id);
CREATE INDEX ix_sessions_state ON sessions(state);
CREATE INDEX ix_sessions_snapshot ON sessions(hardware_snapshot_id);

CREATE TABLE session_streams (
  sid INTEGER PRIMARY KEY AUTOINCREMENT,
  id TEXT NOT NULL UNIQUE,
  session_id TEXT NOT NULL REFERENCES sessions(id) ON DELETE CASCADE,
  process_json TEXT NOT NULL CHECK(json_valid(process_json)),
  swapchain_key TEXT NOT NULL,
  domain TEXT NOT NULL CHECK(domain IN ('app_frame','app_present','displayed','generated')),
  attribution_json TEXT NOT NULL DEFAULT '{}' CHECK(json_valid(attribution_json)),
  frame_gen_classification TEXT,
  frame_gen_status TEXT CHECK(frame_gen_status IS NULL OR frame_gen_status IN ('ok','unsupported','denied','not_collected','lost','invalid','ambiguous'))
);
CREATE INDEX ix_streams_session ON session_streams(session_id);

CREATE TABLE frame_intervals (
  session_sid INTEGER NOT NULL REFERENCES sessions(sid) ON DELETE CASCADE,
  stream_sid INTEGER NOT NULL REFERENCES session_streams(sid) ON DELETE CASCADE,
  seq INTEGER NOT NULL,
  elapsed_ns INTEGER NOT NULL,
  qpc_ticks INTEGER,
  duration_ms REAL NOT NULL CHECK(duration_ms >= 0),
  frame_type TEXT NOT NULL CHECK(frame_type IN ('application','generated','unknown')),
  display_result TEXT NOT NULL CHECK(display_result IN ('displayed','dropped','unknown')),
  cpu_busy_ms REAL,
  cpu_wait_ms REAL,
  gpu_busy_ms REAL,
  gpu_wait_ms REAL,
  flags INTEGER NOT NULL DEFAULT 0,
  PRIMARY KEY (session_sid, stream_sid, seq)
) WITHOUT ROWID;
CREATE INDEX ix_frames_time ON frame_intervals(stream_sid, elapsed_ns);

CREATE TABLE sensor_channels (
  session_sid INTEGER NOT NULL REFERENCES sessions(sid) ON DELETE CASCADE,
  channel_id INTEGER NOT NULL,
  scope TEXT NOT NULL CHECK(scope IN ('system','device','process','thread')),
  entity_id TEXT NOT NULL,
  metric TEXT NOT NULL,
  unit TEXT NOT NULL,
  source TEXT NOT NULL,
  PRIMARY KEY (session_sid, channel_id)
) WITHOUT ROWID;

CREATE TABLE sensor_samples (
  session_sid INTEGER NOT NULL,
  channel_id INTEGER NOT NULL,
  seq INTEGER NOT NULL,
  start_ns INTEGER NOT NULL,
  end_ns INTEGER NOT NULL CHECK(end_ns >= start_ns),
  value REAL,
  status TEXT NOT NULL CHECK(status IN ('ok','unsupported','denied','not_collected','lost','invalid','ambiguous')),
  reason TEXT,
  CHECK((status = 'ok') = (value IS NOT NULL)),
  PRIMARY KEY (session_sid, channel_id, seq),
  FOREIGN KEY (session_sid, channel_id) REFERENCES sensor_channels(session_sid, channel_id) ON DELETE CASCADE
) WITHOUT ROWID;
CREATE INDEX ix_sensors_time ON sensor_samples(session_sid, channel_id, start_ns);

CREATE TABLE events (
  id TEXT PRIMARY KEY,
  session_id TEXT NOT NULL REFERENCES sessions(id) ON DELETE CASCADE,
  kind TEXT NOT NULL,
  start_ns INTEGER NOT NULL,
  end_ns INTEGER NOT NULL CHECK(end_ns >= start_ns),
  window_json TEXT CHECK(window_json IS NULL OR json_valid(window_json)),
  peak REAL,
  value_json TEXT CHECK(value_json IS NULL OR json_valid(value_json)),
  quality TEXT NOT NULL DEFAULT 'ok'
);
CREATE INDEX ix_events_timeline ON events(session_id, start_ns, kind);

CREATE TABLE artifacts (
  id TEXT PRIMARY KEY,
  session_id TEXT REFERENCES sessions(id) ON DELETE CASCADE,
  relpath TEXT NOT NULL UNIQUE CHECK(length(relpath) > 0),
  kind TEXT NOT NULL CHECK(kind IN ('frame_chunk','sensor_chunk','raw_etl','raw_csv','export_json','export_csv','export_html','artwork','other')),
  byte_size INTEGER NOT NULL CHECK(byte_size >= 0),
  sha256 TEXT NOT NULL CHECK(length(sha256) = 64),
  retention TEXT NOT NULL CHECK(retention IN ('keep','ephemeral','user_export')),
  created_utc INTEGER NOT NULL,
  status TEXT NOT NULL DEFAULT 'present' CHECK(status IN ('present','missing','corrupt','purged'))
);
CREATE INDEX ix_artifacts_session ON artifacts(session_id);

CREATE TABLE summaries (
  id TEXT PRIMARY KEY,
  session_id TEXT NOT NULL REFERENCES sessions(id) ON DELETE CASCADE,
  stream_id TEXT REFERENCES session_streams(id) ON DELETE CASCADE,
  domain TEXT NOT NULL CHECK(domain IN ('app_frame','app_present','displayed','generated')),
  selector TEXT NOT NULL,
  algorithm_version TEXT NOT NULL,
  eligible_count INTEGER NOT NULL CHECK(eligible_count >= 0),
  excluded_count INTEGER NOT NULL CHECK(excluded_count >= 0),
  coverage_json TEXT NOT NULL CHECK(json_valid(coverage_json)),
  metrics_json TEXT NOT NULL CHECK(json_valid(metrics_json)),
  created_utc INTEGER NOT NULL
);
CREATE UNIQUE INDEX ux_summaries_key ON summaries(session_id, COALESCE(stream_id, ''), domain, selector, algorithm_version);

CREATE TABLE evidence (
  id TEXT PRIMARY KEY,
  session_id TEXT REFERENCES sessions(id) ON DELETE CASCADE,
  build_id TEXT REFERENCES game_builds(id) ON DELETE CASCADE,
  inspection_evidence_id TEXT REFERENCES inspection_evidence(id) ON DELETE CASCADE,
  source TEXT NOT NULL,
  source_version TEXT NOT NULL DEFAULT '',
  scope TEXT NOT NULL,
  channel_ref TEXT,
  interval_start_ns INTEGER,
  interval_end_ns INTEGER,
  observed_json TEXT NOT NULL CHECK(json_valid(observed_json)),
  statistic TEXT,
  status TEXT NOT NULL CHECK(status IN ('ok','unsupported','denied','not_collected','lost','invalid','ambiguous')),
  method TEXT NOT NULL,
  confidence_basis TEXT NOT NULL,
  CHECK(session_id IS NOT NULL OR build_id IS NOT NULL OR inspection_evidence_id IS NOT NULL)
);
CREATE INDEX ix_evidence_session ON evidence(session_id);

CREATE TABLE findings (
  id TEXT PRIMARY KEY,
  session_id TEXT NOT NULL REFERENCES sessions(id) ON DELETE CASCADE,
  window_start_ns INTEGER,
  window_end_ns INTEGER,
  rule_id TEXT NOT NULL,
  rule_version TEXT NOT NULL,
  classification TEXT NOT NULL,
  severity TEXT NOT NULL CHECK(severity IN ('info','notice','warning')),
  confidence TEXT NOT NULL CHECK(confidence IN ('observed','likely','possible','inconclusive','unavailable')),
  alternatives_json TEXT NOT NULL DEFAULT '[]' CHECK(json_valid(alternatives_json)),
  retest_json TEXT NOT NULL DEFAULT '[]' CHECK(json_valid(retest_json)),
  explanation_json TEXT NOT NULL DEFAULT '{}' CHECK(json_valid(explanation_json)),
  created_utc INTEGER NOT NULL
);
CREATE INDEX ix_findings_session ON findings(session_id, rule_id);

CREATE TABLE finding_evidence (
  finding_id TEXT NOT NULL REFERENCES findings(id) ON DELETE CASCADE,
  evidence_id TEXT NOT NULL REFERENCES evidence(id) ON DELETE CASCADE,
  role TEXT NOT NULL DEFAULT 'supporting' CHECK(role IN ('supporting','contradicting','context')),
  PRIMARY KEY (finding_id, evidence_id)
) WITHOUT ROWID;

CREATE TABLE comparison_runs (
  id TEXT PRIMARY KEY,
  baseline_session_id TEXT NOT NULL REFERENCES sessions(id) ON DELETE RESTRICT,
  target_session_id TEXT REFERENCES sessions(id) ON DELETE RESTRICT,
  target_config_json TEXT CHECK(target_config_json IS NULL OR json_valid(target_config_json)),
  comparison_version TEXT NOT NULL,
  differences_json TEXT NOT NULL CHECK(json_valid(differences_json)),
  result_json TEXT NOT NULL CHECK(json_valid(result_json)),
  created_utc INTEGER NOT NULL,
  CHECK(target_session_id IS NOT NULL OR target_config_json IS NOT NULL)
);
CREATE INDEX ix_comparisons_baseline ON comparison_runs(baseline_session_id);
CREATE INDEX ix_comparisons_target ON comparison_runs(target_session_id);

CREATE TABLE estimates (
  id TEXT PRIMARY KEY,
  requested_config_json TEXT NOT NULL CHECK(json_valid(requested_config_json)),
  conditions_json TEXT NOT NULL CHECK(json_valid(conditions_json)),
  algorithm_version TEXT NOT NULL,
  config_version TEXT NOT NULL,
  status TEXT NOT NULL CHECK(status IN ('measured_reference','estimated','insufficient_evidence','mismatch')),
  interval_type TEXT NOT NULL,
  estimate_json TEXT NOT NULL CHECK(json_valid(estimate_json)),
  sample_count INTEGER NOT NULL CHECK(sample_count >= 0),
  validation_json TEXT CHECK(validation_json IS NULL OR json_valid(validation_json)),
  reasons_json TEXT NOT NULL DEFAULT '[]' CHECK(json_valid(reasons_json)),
  created_utc INTEGER NOT NULL
);

CREATE TABLE estimate_sources (
  estimate_id TEXT NOT NULL REFERENCES estimates(id) ON DELETE CASCADE,
  session_id TEXT NOT NULL REFERENCES sessions(id) ON DELETE RESTRICT,
  role TEXT NOT NULL CHECK(role IN ('matched','held_out','reference')),
  PRIMARY KEY (estimate_id, session_id, role)
) WITHOUT ROWID;
CREATE INDEX ix_estimate_sources_session ON estimate_sources(session_id);

CREATE TABLE import_provenance (
  id TEXT PRIMARY KEY,
  session_id TEXT NOT NULL UNIQUE REFERENCES sessions(id) ON DELETE CASCADE,
  format TEXT NOT NULL,
  format_version TEXT NOT NULL,
  source_label TEXT,
  original_sha256 TEXT NOT NULL UNIQUE CHECK(length(original_sha256) = 64),
  authenticity TEXT NOT NULL DEFAULT 'unverified' CHECK(authenticity IN ('unverified','verified')),
  imported_utc INTEGER NOT NULL
);

CREATE TABLE operations (
  id TEXT PRIMARY KEY,
  kind TEXT NOT NULL,
  status TEXT NOT NULL CHECK(status IN ('running','succeeded','failed','canceled')),
  created_utc INTEGER NOT NULL,
  finished_utc INTEGER,
  error_json TEXT CHECK(error_json IS NULL OR json_valid(error_json)),
  detail_json TEXT CHECK(detail_json IS NULL OR json_valid(detail_json))
);
CREATE INDEX ix_operations_created ON operations(created_utc, id);
)SQL";

}  // namespace ludoris::storage::migrations_sql
