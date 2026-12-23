// Schema version 2 (B5): estimate source roles record which side of a paired-scaling estimate each run was on.
namespace ludoris::storage::migrations_sql {

extern const char* const kEstimateRoles0002;

const char* const kEstimateRoles0002 =
    R"SQL(
CREATE TABLE estimate_sources_v2 (
  estimate_id TEXT NOT NULL REFERENCES estimates(id) ON DELETE CASCADE,
  session_id TEXT NOT NULL REFERENCES sessions(id) ON DELETE RESTRICT,
  role TEXT NOT NULL CHECK(role IN ('baseline','train_a','train_b','holdout_a','holdout_b','matched_run')),
  PRIMARY KEY (estimate_id, session_id, role)
) WITHOUT ROWID;
INSERT INTO estimate_sources_v2(estimate_id, session_id, role)
  SELECT estimate_id, session_id, CASE role WHEN 'held_out' THEN 'holdout_b' ELSE 'matched_run' END FROM estimate_sources;
DROP TABLE estimate_sources;
ALTER TABLE estimate_sources_v2 RENAME TO estimate_sources;
CREATE INDEX ix_estimate_sources_session ON estimate_sources(session_id);
)SQL";

}  // namespace ludoris::storage::migrations_sql
