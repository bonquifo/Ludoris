#pragma once
// Frames and sensor samples are kept in compressed blocks, column by column: a few hours of play is millions of rows.
// Nothing is rounded or left out. The read-only tables frame_intervals and sensor_samples give the rows back, so queries
// read them as before; rows are written with Writer (frame_rows and sensor_rows hold what was stored one by one).
#include "repositories.h"
#include "store.h"

#include <cstdint>
#include <map>
#include <memory>
#include <stop_token>

namespace ludoris::storage::packed {

inline constexpr std::int64_t kBlockRows = 4096;

// Registers frame_intervals and sensor_samples on a connection. Returns an SQLite result code.
int registerTables(sqlite3* db);

// Writes the rows of one session as blocks, inside the caller's transaction. finish() writes what is left over.
class Writer {
public:
    Writer(Connection& db, std::int64_t sessionSid);
    ~Writer();
    Writer(const Writer&) = delete;
    Writer& operator=(const Writer&) = delete;

    Status add(std::int64_t streamSid, const FrameRow& row);
    Status add(const SensorRow& row);
    Status finish();

    struct State;

private:
    std::unique_ptr<State> state_;
};

// Packs up to `maxBlocks` blocks of one session's rows that are still stored one by one (recordings made before packing),
// inside the caller's transaction. Returns how many rows were packed; 0 means none are left.
Result<std::int64_t> packSome(Connection& db, int maxBlocks);

struct CompactReport {
    std::int64_t rowsPacked = 0;
    std::int64_t bytesBefore = 0;
    std::int64_t bytesAfter = 0;
};
// Packs everything that is still stored row by row, a few blocks at a time so that others can use the store in between,
// then gives the freed space back to the disk when it is worth it.
Result<CompactReport> compact(Store& store, std::stop_token stop = {});

}  // namespace ludoris::storage::packed
