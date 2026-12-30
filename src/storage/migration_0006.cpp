// Schema version 6: two optional PresentMon columns, PC Latency (the game's own latency events) and hybrid presents
// (frames copied between graphics adapters).
namespace ludoris::storage::migrations_sql {

extern const char* const kFrameExtras0006;

const char* const kFrameExtras0006 =
    R"SQL(
ALTER TABLE frame_intervals ADD COLUMN ms_pc_latency REAL;
ALTER TABLE frame_intervals ADD COLUMN hybrid_present INTEGER CHECK(hybrid_present IS NULL OR hybrid_present IN (0,1));
)SQL";

}  // namespace ludoris::storage::migrations_sql
