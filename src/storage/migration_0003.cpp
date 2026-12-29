// Schema version 3 (GAME_INSIGHT_PLAN): per-frame timings PresentMon already reports, how each stream was presented,
// and facts observed about a recording (threads, display mode, settings and so on).
namespace ludoris::storage::migrations_sql {

extern const char* const kInsight0003;

const char* const kInsight0003 =
    R"SQL(
ALTER TABLE frame_intervals ADD COLUMN ms_in_present_api REAL;
ALTER TABLE frame_intervals ADD COLUMN ms_until_displayed REAL;
ALTER TABLE frame_intervals ADD COLUMN ms_gpu_latency REAL;
ALTER TABLE frame_intervals ADD COLUMN ms_gpu_time REAL;
ALTER TABLE frame_intervals ADD COLUMN ms_animation_error REAL;

CREATE TABLE stream_present_modes (
  stream_sid INTEGER NOT NULL REFERENCES session_streams(sid) ON DELETE CASCADE,
  first_seq INTEGER NOT NULL,
  last_seq INTEGER NOT NULL CHECK(last_seq >= first_seq),
  present_mode TEXT NOT NULL,
  sync_interval INTEGER,
  allows_tearing INTEGER CHECK(allows_tearing IS NULL OR allows_tearing IN (0, 1)),
  present_flags INTEGER,
  PRIMARY KEY (stream_sid, first_seq)
) WITHOUT ROWID;

CREATE TABLE session_facts (
  session_id TEXT NOT NULL REFERENCES sessions(id) ON DELETE CASCADE,
  kind TEXT NOT NULL CHECK(length(kind) BETWEEN 1 AND 48),
  seq INTEGER NOT NULL,
  value_json TEXT NOT NULL CHECK(json_valid(value_json)),
  PRIMARY KEY (session_id, kind, seq)
) WITHOUT ROWID;

-- The settings file the player pointed Ludoris at, for games it has no known location for.
CREATE TABLE game_settings_files (
  game_id TEXT PRIMARY KEY REFERENCES games(id) ON DELETE CASCADE,
  path TEXT NOT NULL CHECK(length(path) BETWEEN 1 AND 2048)
);

-- A guided experiment: one recording, one change the player makes, a second recording, and what came of it.
CREATE TABLE experiments (
  id TEXT PRIMARY KEY CHECK(length(id) = 36),
  game_id TEXT NOT NULL REFERENCES games(id) ON DELETE CASCADE,
  question TEXT NOT NULL CHECK(length(question) BETWEEN 1 AND 32),
  baseline_session_id TEXT NOT NULL REFERENCES sessions(id) ON DELETE CASCADE,
  candidate_session_id TEXT REFERENCES sessions(id) ON DELETE CASCADE,
  verdict_json TEXT CHECK(verdict_json IS NULL OR json_valid(verdict_json)),
  created_utc INTEGER NOT NULL
);
)SQL";

}  // namespace ludoris::storage::migrations_sql
