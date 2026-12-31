// Schema 8: frames and sensor samples are kept in compressed blocks (packed.h). Rows stored one by one stay readable and
// are packed afterwards; frame_intervals and sensor_samples become read-only tables over both.
namespace ludoris::storage::migrations_sql {

extern const char* const kPackedRows0008 = R"sql(
ALTER TABLE frame_intervals RENAME TO frame_rows;
DROP INDEX ix_frames_time;
ALTER TABLE sensor_samples RENAME TO sensor_rows;
DROP INDEX ix_sensors_time;

CREATE TABLE frame_chunks (
  session_sid INTEGER NOT NULL REFERENCES sessions(sid) ON DELETE CASCADE,
  stream_sid INTEGER NOT NULL REFERENCES session_streams(sid) ON DELETE CASCADE,
  first_seq INTEGER NOT NULL,
  rows INTEGER NOT NULL CHECK(rows > 0),
  data BLOB NOT NULL,
  PRIMARY KEY (session_sid, stream_sid, first_seq)
);
CREATE INDEX ix_frame_chunks_stream ON frame_chunks(stream_sid, session_sid, first_seq);

CREATE TABLE sensor_chunks (
  session_sid INTEGER NOT NULL,
  channel_id INTEGER NOT NULL,
  first_seq INTEGER NOT NULL,
  rows INTEGER NOT NULL CHECK(rows > 0),
  data BLOB NOT NULL,
  PRIMARY KEY (session_sid, channel_id, first_seq),
  FOREIGN KEY (session_sid, channel_id) REFERENCES sensor_channels(session_sid, channel_id) ON DELETE CASCADE
);
)sql";

}  // namespace ludoris::storage::migrations_sql
