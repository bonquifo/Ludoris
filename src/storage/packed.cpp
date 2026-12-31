#include "packed.h"

#include <zlib.h>

#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

namespace ludoris::storage::packed {
namespace {

enum class Kind { Int, Real, Text };

struct Table {
    const char* view;      // the read-only table queries use
    const char* rows;      // rows stored one by one
    const char* blocks;    // the packed blocks
    const char* owner;     // the column the rows of a block share besides the session
    bool ownerIsUnique;    // whether the owner alone tells the session
    const char* declare;   // the columns of `view`, in order: session, owner, then the data columns
    std::vector<const char*> names;
    std::vector<Kind> kinds;
    int elapsed = -1, qpc = -1;   // elapsed time is stored against the performance counter, which it follows
};

const Table& frames() {
    static const Table table{
        "frame_intervals",
        "frame_rows",
        "frame_chunks",
        "stream_sid",
        true,
        "CREATE TABLE x(session_sid INTEGER, stream_sid INTEGER, seq INTEGER, elapsed_ns INTEGER, qpc_ticks INTEGER, duration_ms REAL, "
        "frame_type TEXT, display_result TEXT, cpu_busy_ms REAL, cpu_wait_ms REAL, gpu_busy_ms REAL, gpu_wait_ms REAL, flags INTEGER, "
        "ms_in_present_api REAL, ms_until_displayed REAL, ms_gpu_latency REAL, ms_gpu_time REAL, ms_animation_error REAL, "
        "ms_pc_latency REAL, hybrid_present INTEGER)",
        {"seq", "elapsed_ns", "qpc_ticks", "duration_ms", "frame_type", "display_result", "cpu_busy_ms", "cpu_wait_ms", "gpu_busy_ms",
         "gpu_wait_ms", "flags", "ms_in_present_api", "ms_until_displayed", "ms_gpu_latency", "ms_gpu_time", "ms_animation_error",
         "ms_pc_latency", "hybrid_present"},
        {Kind::Int, Kind::Int, Kind::Int, Kind::Real, Kind::Text, Kind::Text, Kind::Real, Kind::Real, Kind::Real, Kind::Real, Kind::Int,
         Kind::Real, Kind::Real, Kind::Real, Kind::Real, Kind::Real, Kind::Real, Kind::Int},
        1,
        2};
    return table;
}

const Table& sensors() {
    static const Table table{
        "sensor_samples",
        "sensor_rows",
        "sensor_chunks",
        "channel_id",
        false,
        "CREATE TABLE x(session_sid INTEGER, channel_id INTEGER, seq INTEGER, start_ns INTEGER, end_ns INTEGER, value REAL, "
        "status TEXT, reason TEXT)",
        {"seq", "start_ns", "end_ns", "value", "status", "reason"},
        {Kind::Int, Kind::Int, Kind::Int, Kind::Real, Kind::Text, Kind::Text}};
    return table;
}

// The values of one column in one block. A missing value holds 0 or "" and is not marked present.
struct Column {
    std::vector<std::uint8_t> present;
    std::vector<std::int64_t> ints;
    std::vector<double> reals;
    std::vector<std::string> texts;

    void addNull(Kind kind) {
        present.push_back(0);
        if (kind == Kind::Int) ints.push_back(0);
        else if (kind == Kind::Real) reals.push_back(0);
        else texts.emplace_back();
    }
    void addInt(std::int64_t v) {
        present.push_back(1);
        ints.push_back(v);
    }
    void addReal(double v) {
        present.push_back(1);
        reals.push_back(v);
    }
    void addText(std::string v) {
        present.push_back(1);
        texts.push_back(std::move(v));
    }
    bool same(const Column& other) const {
        return present == other.present && ints == other.ints && texts == other.texts && reals.size() == other.reals.size() &&
               (reals.empty() || std::memcmp(reals.data(), other.reals.data(), reals.size() * sizeof(double)) == 0);
    }
};

struct Block {
    std::vector<Column> columns;
    std::size_t rows() const { return columns.empty() ? 0 : columns.front().present.size(); }
};

// ---- the stored form ----
// block:  u8 version, u8 columns, u32 rows, then for each column u32 length, then the columns.
// column: u8 encoding, then nothing (all missing), the owner it equals (copy), or u8 hasMissing, u32 size, deflated bytes.

enum Encoding : std::uint8_t { kAllMissing, kIntSteps, kIntAfterCounter, kDecimal4, kFloat32, kFloat64, kWords, kCopy };
constexpr std::uint8_t kVersion = 1;
constexpr double kDecimals = 10000.0;          // PresentMon writes milliseconds with four decimals
constexpr std::int64_t kCounterNs = 100;       // nanoseconds in one tick of the usual 10 MHz performance counter

using Bytes = std::vector<std::uint8_t>;

template <class T>
void put(Bytes& out, T value) {
    const auto* p = reinterpret_cast<const std::uint8_t*>(&value);
    out.insert(out.end(), p, p + sizeof(T));
}

struct Reader {
    const std::uint8_t* p;
    const std::uint8_t* end;
    template <class T>
    bool take(T& value) {
        if (static_cast<std::size_t>(end - p) < sizeof(T)) return false;
        std::memcpy(&value, p, sizeof(T));
        p += sizeof(T);
        return true;
    }
};

// Bytes of the same weight are put together: the high bytes of neighbouring values are mostly alike and pack well.
template <class T>
void putShuffled(Bytes& out, const std::vector<T>& values) {
    const std::size_t at = out.size(), n = values.size();
    out.resize(at + n * sizeof(T));
    for (std::size_t i = 0; i < n; ++i) {
        std::uint8_t bytes[sizeof(T)];
        std::memcpy(bytes, &values[i], sizeof(T));
        for (std::size_t b = 0; b < sizeof(T); ++b) out[at + b * n + i] = bytes[b];
    }
}

template <class T>
bool takeShuffled(Reader& in, std::size_t n, std::vector<T>& values) {
    if (static_cast<std::size_t>(in.end - in.p) < n * sizeof(T)) return false;
    values.resize(n);
    for (std::size_t i = 0; i < n; ++i) {
        std::uint8_t bytes[sizeof(T)];
        for (std::size_t b = 0; b < sizeof(T); ++b) bytes[b] = in.p[b * n + i];
        std::memcpy(&values[i], bytes, sizeof(T));
    }
    in.p += n * sizeof(T);
    return true;
}

bool sameBits(double a, double b) { return std::bit_cast<std::uint64_t>(a) == std::bit_cast<std::uint64_t>(b); }

// Wrapping arithmetic: the differences of any two 64-bit values can be stored and undone.
std::int64_t plus(std::int64_t a, std::int64_t b) {
    return static_cast<std::int64_t>(static_cast<std::uint64_t>(a) + static_cast<std::uint64_t>(b));
}
std::int64_t minus(std::int64_t a, std::int64_t b) {
    return static_cast<std::int64_t>(static_cast<std::uint64_t>(a) - static_cast<std::uint64_t>(b));
}
std::int64_t counterNs(std::int64_t ticks) {
    return static_cast<std::int64_t>(static_cast<std::uint64_t>(ticks) * static_cast<std::uint64_t>(kCounterNs));
}

bool complete(const Column& c) { return std::find(c.present.begin(), c.present.end(), 0) == c.present.end(); }

Bytes encodeColumn(const Table& table, const Block& block, int index) {
    const Column& column = block.columns[static_cast<std::size_t>(index)];
    const std::size_t rows = column.present.size();
    const auto presentCount = static_cast<std::size_t>(std::count(column.present.begin(), column.present.end(), 1));
    Bytes out;
    if (presentCount == 0) {
        put(out, kAllMissing);
        return out;
    }
    const bool missing = presentCount != rows;
    Bytes raw;
    if (missing) raw = column.present;
    std::uint8_t encoding = kWords;
    const Kind kind = table.kinds[static_cast<std::size_t>(index)];
    if (kind == Kind::Int) {
        encoding = kIntSteps;
        std::vector<std::int64_t> values;
        values.reserve(presentCount);
        const bool afterCounter = index == table.elapsed && !missing && complete(block.columns[static_cast<std::size_t>(table.qpc)]);
        if (afterCounter) encoding = kIntAfterCounter;
        std::int64_t last = 0;
        for (std::size_t i = 0; i < rows; ++i) {
            if (!column.present[i]) continue;
            std::int64_t v = column.ints[i];
            if (afterCounter) v = minus(v, counterNs(block.columns[static_cast<std::size_t>(table.qpc)].ints[i]));
            values.push_back(minus(v, last));
            last = v;
        }
        putShuffled(raw, values);
    } else if (kind == Kind::Real) {
        std::vector<double> values;
        values.reserve(presentCount);
        for (std::size_t i = 0; i < rows; ++i)
            if (column.present[i]) values.push_back(column.reals[i]);
        const bool decimal = std::all_of(values.begin(), values.end(), [](double v) {
            return std::abs(v) < 1e12 && sameBits(static_cast<double>(std::llround(v * kDecimals)) / kDecimals, v);
        });
        const bool single = !decimal && std::all_of(values.begin(), values.end(), [](double v) {
            return std::abs(v) < 1e38 && sameBits(static_cast<double>(static_cast<float>(v)), v);
        });
        if (decimal) {
            encoding = kDecimal4;
            std::vector<std::int64_t> scaled;
            scaled.reserve(values.size());
            for (const double v : values) scaled.push_back(std::llround(v * kDecimals));
            putShuffled(raw, scaled);
        } else if (single) {
            encoding = kFloat32;
            std::vector<float> narrow;
            narrow.reserve(values.size());
            for (const double v : values) narrow.push_back(static_cast<float>(v));
            putShuffled(raw, narrow);
        } else {
            encoding = kFloat64;
            putShuffled(raw, values);
        }
    } else {
        std::vector<std::string> words;
        std::vector<std::uint16_t> picks;
        for (std::size_t i = 0; i < rows; ++i) {
            if (!column.present[i]) continue;
            auto at = std::find(words.begin(), words.end(), column.texts[i]);
            if (at == words.end()) at = words.insert(words.end(), column.texts[i]);
            picks.push_back(static_cast<std::uint16_t>(at - words.begin()));
        }
        put(raw, static_cast<std::uint16_t>(words.size()));
        for (const auto& w : words) {
            put(raw, static_cast<std::uint32_t>(w.size()));
            raw.insert(raw.end(), w.begin(), w.end());
        }
        putShuffled(raw, picks);
    }
    put(out, encoding);
    put(out, static_cast<std::uint8_t>(missing ? 1 : 0));
    put(out, static_cast<std::uint32_t>(raw.size()));
    uLongf packedSize = compressBound(static_cast<uLong>(raw.size()));
    const std::size_t head = out.size();
    out.resize(head + packedSize);
    // Cannot fail: the destination is as large as compressBound asks for.
    (void)compress2(out.data() + head, &packedSize, raw.data(), static_cast<uLong>(raw.size()), 6);
    out.resize(head + packedSize);
    return out;
}

// A view of one column's stored bytes inside a block.
struct Stored {
    const std::uint8_t* data = nullptr;
    std::size_t size = 0;
};

bool locate(const std::uint8_t* data, std::size_t size, std::size_t columns, std::uint32_t& rows, std::vector<Stored>& out) {
    Reader in{data, data + size};
    std::uint8_t version = 0, count = 0;
    if (!in.take(version) || !in.take(count) || !in.take(rows)) return false;
    if (version != kVersion || count != columns || rows == 0 || rows > static_cast<std::uint32_t>(kBlockRows)) return false;
    std::vector<std::uint32_t> lengths(count);
    for (auto& length : lengths)
        if (!in.take(length)) return false;
    out.clear();
    for (const auto length : lengths) {
        if (static_cast<std::size_t>(in.end - in.p) < length || length == 0) return false;
        out.push_back({in.p, length});
        in.p += length;
    }
    return true;
}

// Decodes a column that is not a copy. `counter` is the decoded performance counter, for the column stored against it.
bool decodeColumn(Stored stored, Kind kind, std::size_t rows, const Column* counter, Column& out) {
    Reader in{stored.data, stored.data + stored.size};
    std::uint8_t encoding = 0;
    if (!in.take(encoding)) return false;
    out = Column{};
    out.present.assign(rows, 0);
    if (kind == Kind::Int) out.ints.assign(rows, 0);
    else if (kind == Kind::Real) out.reals.assign(rows, 0);
    else out.texts.assign(rows, {});
    if (encoding == kAllMissing) return true;
    std::uint8_t missing = 0;
    std::uint32_t rawSize = 0;
    if (!in.take(missing) || !in.take(rawSize) || rawSize > 64u * 1024 * 1024) return false;
    Bytes raw(rawSize);
    uLongf got = rawSize;
    if (uncompress(raw.data(), &got, in.p, static_cast<uLong>(in.end - in.p)) != Z_OK || got != rawSize) return false;
    Reader body{raw.data(), raw.data() + raw.size()};
    if (missing) {
        if (raw.size() < rows) return false;
        std::copy(raw.begin(), raw.begin() + static_cast<std::ptrdiff_t>(rows), out.present.begin());
        body.p += rows;
    } else {
        out.present.assign(rows, 1);
    }
    const auto n = static_cast<std::size_t>(std::count(out.present.begin(), out.present.end(), 1));
    const auto place = [&](auto& target, const auto& values) {
        std::size_t at = 0;
        for (std::size_t i = 0; i < rows; ++i)
            if (out.present[i]) target[i] = values[at++];
    };
    if (encoding == kIntSteps || encoding == kIntAfterCounter) {
        std::vector<std::int64_t> values;
        if (kind != Kind::Int || !takeShuffled(body, n, values)) return false;
        std::int64_t sum = 0;
        for (auto& v : values) v = sum = plus(sum, v);
        place(out.ints, values);
        if (encoding == kIntAfterCounter) {
            if (!counter || counter->ints.size() != rows) return false;
            for (std::size_t i = 0; i < rows; ++i) out.ints[i] = plus(out.ints[i], counterNs(counter->ints[i]));
        }
    } else if (encoding == kDecimal4) {
        std::vector<std::int64_t> values;
        if (kind != Kind::Real || !takeShuffled(body, n, values)) return false;
        std::vector<double> reals;
        reals.reserve(n);
        for (const auto v : values) reals.push_back(static_cast<double>(v) / kDecimals);
        place(out.reals, reals);
    } else if (encoding == kFloat32) {
        std::vector<float> values;
        if (kind != Kind::Real || !takeShuffled(body, n, values)) return false;
        place(out.reals, values);
    } else if (encoding == kFloat64) {
        std::vector<double> values;
        if (kind != Kind::Real || !takeShuffled(body, n, values)) return false;
        place(out.reals, values);
    } else if (encoding == kWords) {
        std::uint16_t count = 0;
        if (kind != Kind::Text || !body.take(count)) return false;
        std::vector<std::string> words;
        for (std::uint16_t i = 0; i < count; ++i) {
            std::uint32_t length = 0;
            if (!body.take(length) || static_cast<std::size_t>(body.end - body.p) < length) return false;
            words.emplace_back(reinterpret_cast<const char*>(body.p), length);
            body.p += length;
        }
        std::vector<std::uint16_t> picks;
        if (!takeShuffled(body, n, picks)) return false;
        std::vector<std::string> texts;
        texts.reserve(n);
        for (const auto pick : picks) {
            if (pick >= words.size()) return false;
            texts.push_back(words[pick]);
        }
        place(out.texts, texts);
    } else {
        return false;
    }
    return true;
}

std::string blockSql(const Table& t) {
    return std::string("SELECT data FROM ") + t.blocks + " WHERE session_sid = ? AND " + t.owner + " = ? AND first_seq = ?;";
}

// ---- writing ----

struct LastBlock {
    std::int64_t firstSeq = -1;
    Block block;
    std::vector<bool> copied;
};

struct Pending {
    std::map<std::int64_t, Block> open;       // by owner
    std::map<std::int64_t, LastBlock> last;   // the block last written for each owner, to store equal columns once
};

Status writeBlock(Connection& db, const Table& table, std::int64_t session, std::int64_t owner, Pending& pending) {
    Block& block = pending.open[owner];
    const std::size_t rows = block.rows();
    if (rows == 0) return Ok();
    const std::int64_t firstSeq = block.columns.front().ints.front();
    std::vector<Bytes> columns;
    std::vector<bool> copied(table.names.size(), false);
    for (std::size_t c = 0; c < table.names.size(); ++c) {
        // The same presents are seen in several streams, and sensors are read at the same instants: store that once.
        std::int64_t twin = -1;
        for (const auto& [other, last] : pending.last) {
            if (other == owner || last.firstSeq != firstSeq || last.copied[c] || !last.block.columns[c].same(block.columns[c])) continue;
            // Elapsed time is stored against the counter and read back with this block's own, so that must be the same too.
            if (static_cast<int>(c) == table.elapsed &&
                !last.block.columns[static_cast<std::size_t>(table.qpc)].same(block.columns[static_cast<std::size_t>(table.qpc)]))
                continue;
            twin = other;
            break;
        }
        Bytes bytes = encodeColumn(table, block, static_cast<int>(c));
        if (twin >= 0 && bytes.size() > 1 + sizeof(std::int64_t)) {
            bytes.clear();
            put(bytes, kCopy);
            put(bytes, twin);
            copied[c] = true;
        }
        columns.push_back(std::move(bytes));
    }
    Bytes data;
    put(data, kVersion);
    put(data, static_cast<std::uint8_t>(columns.size()));
    put(data, static_cast<std::uint32_t>(rows));
    for (const auto& c : columns) put(data, static_cast<std::uint32_t>(c.size()));
    for (const auto& c : columns) data.insert(data.end(), c.begin(), c.end());

    const std::string sql = std::string("INSERT INTO ") + table.blocks + "(session_sid, " + table.owner +
                            ", first_seq, rows, data) VALUES(?,?,?,?,?);";
    sqlite3_stmt* st = nullptr;
    if (const int rc = sqlite3_prepare_v2(db.handle(), sql.c_str(), -1, &st, nullptr); rc != SQLITE_OK) return db.error(rc, "pack rows");
    sqlite3_bind_int64(st, 1, session);
    sqlite3_bind_int64(st, 2, owner);
    sqlite3_bind_int64(st, 3, firstSeq);
    sqlite3_bind_int64(st, 4, static_cast<std::int64_t>(rows));
    sqlite3_bind_blob(st, 5, data.data(), static_cast<int>(data.size()), SQLITE_STATIC);
    const int stepped = sqlite3_step(st);
    const int rc = sqlite3_finalize(st);
    if (stepped != SQLITE_DONE) return db.error(rc, "pack rows");

    LastBlock& last = pending.last[owner];
    last.firstSeq = firstSeq;
    last.block = std::move(block);
    last.copied = std::move(copied);
    block = Block{};
    return Ok();
}

Block& blockFor(const Table& table, Pending& pending, std::int64_t owner) {
    Block& block = pending.open[owner];
    if (block.columns.empty()) block.columns.resize(table.names.size());
    return block;
}

void addValue(Column& column, const std::optional<double>& v) {
    if (v) column.addReal(*v);
    else column.addNull(Kind::Real);
}

Error refused(const char* why) { return makeError(ErrorCode::IntegrityError, Subsystem::Storage, "A recorded row is not valid.", why); }

}  // namespace

struct Writer::State {
    Connection& db;
    std::int64_t session;
    Pending frames, sensors;
};

Writer::Writer(Connection& db, std::int64_t sessionSid) : state_(new State{db, sessionSid, {}, {}}) {}
Writer::~Writer() = default;

Status Writer::add(std::int64_t streamSid, const FrameRow& f) {
    if (!(f.durationMs >= 0)) return refused("a frame duration below zero");
    Block& b = blockFor(frames(), state_->frames, streamSid);
    auto* c = b.columns.data();
    c[0].addInt(f.seq);
    c[1].addInt(f.elapsedNs);
    if (f.qpcTicks) c[2].addInt(*f.qpcTicks);
    else c[2].addNull(Kind::Int);
    c[3].addReal(f.durationMs);
    c[4].addText(std::string(toString(f.frameType)));
    c[5].addText(std::string(toString(f.displayResult)));
    addValue(c[6], f.cpuBusyMs);
    addValue(c[7], f.cpuWaitMs);
    addValue(c[8], f.gpuBusyMs);
    addValue(c[9], f.gpuWaitMs);
    c[10].addInt(f.flags);
    addValue(c[11], f.inPresentApiMs);
    addValue(c[12], f.untilDisplayedMs);
    addValue(c[13], f.gpuLatencyMs);
    addValue(c[14], f.gpuTimeMs);
    addValue(c[15], f.animationErrorMs);
    addValue(c[16], f.pcLatencyMs);
    if (f.hybridPresent) c[17].addInt(*f.hybridPresent ? 1 : 0);
    else c[17].addNull(Kind::Int);
    if (b.rows() < static_cast<std::size_t>(kBlockRows)) return Ok();
    return writeBlock(state_->db, frames(), state_->session, streamSid, state_->frames);
}

Status Writer::add(const SensorRow& s) {
    if ((s.status == MetricStatus::Ok) != s.value.has_value()) return refused("a sensor value that does not match its status");
    Block& b = blockFor(sensors(), state_->sensors, s.channelId);
    auto* c = b.columns.data();
    c[0].addInt(s.seq);
    c[1].addInt(s.startNs);
    c[2].addInt(s.endNs);
    addValue(c[3], s.value);
    c[4].addText(std::string(toString(s.status)));
    if (s.reason.empty()) c[5].addNull(Kind::Text);
    else c[5].addText(s.reason);
    if (b.rows() < static_cast<std::size_t>(kBlockRows)) return Ok();
    return writeBlock(state_->db, sensors(), state_->session, s.channelId, state_->sensors);
}

Status Writer::finish() {
    for (auto& [owner, block] : state_->frames.open)
        LUDORIS_CHECK(writeBlock(state_->db, frames(), state_->session, owner, state_->frames));
    for (auto& [owner, block] : state_->sensors.open)
        LUDORIS_CHECK(writeBlock(state_->db, sensors(), state_->session, owner, state_->sensors));
    return Ok();
}

namespace {

Result<std::int64_t> packTable(Connection& db, const Table& table, int& blocksLeft) {
    std::int64_t session = 0;
    {
        LUDORIS_TRY(st, db.prepare(std::string("SELECT session_sid FROM ") + table.rows + " LIMIT 1;"));
        LUDORIS_TRY(row, st.value().step());
        if (!row.value()) return std::int64_t{0};
        session = st.value().i64(0);
    }
    std::vector<std::int64_t> owners;
    {
        LUDORIS_TRY(st, db.prepare(std::string("SELECT DISTINCT ") + table.owner + " FROM " + table.rows + " WHERE session_sid = ? ORDER BY 1;"));
        st.value().bind(1, session);
        for (;;) {
            LUDORIS_TRY(row, st.value().step());
            if (!row.value()) break;
            owners.push_back(st.value().i64(0));
        }
    }
    std::string columns;
    for (const char* name : table.names) columns += std::string(columns.empty() ? "" : ", ") + name;
    const std::string read = "SELECT " + columns + " FROM " + table.rows + " WHERE session_sid = ? AND " + table.owner +
                             " = ? ORDER BY seq LIMIT " + std::to_string(kBlockRows) + ";";
    const std::string drop = std::string("DELETE FROM ") + table.rows + " WHERE session_sid = ? AND " + table.owner + " = ? AND seq <= ?;";

    // One block of each owner in turn, so that blocks which hold the same values are written next to each other.
    Pending pending;
    std::int64_t packed = 0;
    bool any = true;
    while (any && blocksLeft > 0) {
        any = false;
        for (const auto owner : owners) {
            Block& block = blockFor(table, pending, owner);
            {
                sqlite3_stmt* st = nullptr;
                if (const int rc = sqlite3_prepare_v2(db.handle(), read.c_str(), -1, &st, nullptr); rc != SQLITE_OK)
                    return db.error(rc, "pack rows");
                sqlite3_bind_int64(st, 1, session);
                sqlite3_bind_int64(st, 2, owner);
                int stepped = SQLITE_ROW;
                while ((stepped = sqlite3_step(st)) == SQLITE_ROW)
                    for (int c = 0; c < static_cast<int>(table.names.size()); ++c) {
                        Column& column = block.columns[static_cast<std::size_t>(c)];
                        const Kind kind = table.kinds[static_cast<std::size_t>(c)];
                        if (sqlite3_column_type(st, c) == SQLITE_NULL) column.addNull(kind);
                        else if (kind == Kind::Int) column.addInt(sqlite3_column_int64(st, c));
                        else if (kind == Kind::Real) column.addReal(sqlite3_column_double(st, c));
                        else column.addText(std::string(reinterpret_cast<const char*>(sqlite3_column_text(st, c)),
                                                        static_cast<std::size_t>(sqlite3_column_bytes(st, c))));
                    }
                const int rc = sqlite3_finalize(st);
                if (stepped != SQLITE_DONE) return db.error(rc, "pack rows");
            }
            if (block.rows() == 0) continue;
            any = true;
            const std::int64_t lastSeq = block.columns.front().ints.back();
            packed += static_cast<std::int64_t>(block.rows());
            LUDORIS_CHECK(writeBlock(db, table, session, owner, pending));
            LUDORIS_TRY(st, db.prepare(drop));
            st.value().bind(1, session).bind(2, owner).bind(3, lastSeq);
            LUDORIS_CHECK(st.value().run());
            --blocksLeft;
        }
    }
    return packed;
}

// ---- reading: an eponymous read-only virtual table over the blocks and the rows ----

struct VTab {
    sqlite3_vtab base{};
    sqlite3* db = nullptr;
    const Table* table = nullptr;
};

struct Cursor {
    sqlite3_vtab_cursor base{};
    sqlite3_stmt* blocks = nullptr;   // session, owner, rows, data, first_seq
    sqlite3_stmt* rows = nullptr;     // session, owner, then the data columns
    bool haveBlock = false, haveRow = false, fromBlock = false;
    std::size_t at = 0, count = 0;
    std::vector<Stored> stored;
    std::vector<Column> columns;
    std::vector<bool> decoded;
    sqlite3_int64 rowid = 0;
};

void finalizeCursor(Cursor& c) {
    sqlite3_finalize(c.blocks);
    sqlite3_finalize(c.rows);
    c.blocks = c.rows = nullptr;
}

int fail(Cursor& c, const char* message) {
    sqlite3_free(c.base.pVtab->zErrMsg);
    c.base.pVtab->zErrMsg = sqlite3_mprintf("%s", message);
    return SQLITE_CORRUPT;
}

int nextBlock(Cursor& c) {
    const Table& table = *reinterpret_cast<VTab*>(c.base.pVtab)->table;
    c.at = 0;
    const int rc = sqlite3_step(c.blocks);
    c.haveBlock = rc == SQLITE_ROW;
    if (rc == SQLITE_DONE) return SQLITE_OK;
    if (rc != SQLITE_ROW) return rc;
    std::uint32_t count = 0;
    const auto* data = static_cast<const std::uint8_t*>(sqlite3_column_blob(c.blocks, 3));
    const auto size = static_cast<std::size_t>(sqlite3_column_bytes(c.blocks, 3));
    if (!data || !locate(data, size, table.names.size(), count, c.stored)) return fail(c, "a packed block of rows is damaged");
    c.count = count;
    c.decoded.assign(table.names.size(), false);
    c.columns.resize(table.names.size());
    return SQLITE_OK;
}

int nextRow(Cursor& c) {
    const int rc = sqlite3_step(c.rows);
    c.haveRow = rc == SQLITE_ROW;
    return rc == SQLITE_ROW || rc == SQLITE_DONE ? SQLITE_OK : rc;
}

// Decodes one column of the block the cursor is in, following a copy to the block it was stored in.
int need(Cursor& c, int index) {
    const auto i = static_cast<std::size_t>(index);
    if (c.decoded[i]) return SQLITE_OK;
    auto* vtab = reinterpret_cast<VTab*>(c.base.pVtab);
    const Table& table = *vtab->table;
    const Column* counter = nullptr;
    const auto counterFor = [&](Stored stored) -> int {
        if (stored.data[0] != kIntAfterCounter) return SQLITE_OK;
        if (index != table.elapsed) return fail(c, "a packed block of rows is damaged");
        if (const int rc = need(c, table.qpc); rc != SQLITE_OK) return rc;
        counter = &c.columns[static_cast<std::size_t>(table.qpc)];
        return SQLITE_OK;
    };
    const Stored own = c.stored[i];
    if (own.data[0] != kCopy) {
        if (const int rc = counterFor(own); rc != SQLITE_OK) return rc;
        if (!decodeColumn(own, table.kinds[i], c.count, counter, c.columns[i])) return fail(c, "a packed block of rows is damaged");
        c.decoded[i] = true;
        return SQLITE_OK;
    }
    if (own.size != 1 + sizeof(std::int64_t)) return fail(c, "a packed block of rows is damaged");
    std::int64_t owner = 0;
    std::memcpy(&owner, own.data + 1, sizeof(owner));
    sqlite3_stmt* st = nullptr;
    if (const int rc = sqlite3_prepare_v2(vtab->db, blockSql(table).c_str(), -1, &st, nullptr); rc != SQLITE_OK) return rc;
    sqlite3_bind_int64(st, 1, sqlite3_column_int64(c.blocks, 0));
    sqlite3_bind_int64(st, 2, owner);
    sqlite3_bind_int64(st, 3, sqlite3_column_int64(c.blocks, 4));
    int result = SQLITE_CORRUPT;
    if (sqlite3_step(st) == SQLITE_ROW) {
        std::uint32_t count = 0;
        std::vector<Stored> theirs;
        const auto* data = static_cast<const std::uint8_t*>(sqlite3_column_blob(st, 0));
        const auto size = static_cast<std::size_t>(sqlite3_column_bytes(st, 0));
        // A column stored against the counter is only copied between blocks with the same counter (writeBlock).
        if (data && locate(data, size, table.names.size(), count, theirs) && count == c.count && theirs[i].data[0] != kCopy) {
            result = counterFor(theirs[i]);
            if (result == SQLITE_OK && !decodeColumn(theirs[i], table.kinds[i], c.count, counter, c.columns[i])) result = SQLITE_CORRUPT;
        }
    }
    sqlite3_finalize(st);
    if (result != SQLITE_OK) return fail(c, "a packed block of rows refers to a block that is missing or damaged");
    c.decoded[i] = true;
    return SQLITE_OK;
}

// Both sources are in (session, owner, seq) order; the earlier one is next.
int choose(Cursor& c) {
    if (!c.haveBlock || !c.haveRow) {
        c.fromBlock = c.haveBlock;
        return SQLITE_OK;
    }
    for (int key = 0; key < 2; ++key) {
        const auto block = sqlite3_column_int64(c.blocks, key), row = sqlite3_column_int64(c.rows, key);
        if (block != row) {
            c.fromBlock = block < row;
            return SQLITE_OK;
        }
    }
    if (const int rc = need(c, 0); rc != SQLITE_OK) return rc;
    c.fromBlock = c.columns[0].ints[c.at] < sqlite3_column_int64(c.rows, 2);
    return SQLITE_OK;
}

int xConnect(sqlite3* db, void* aux, int, const char* const*, sqlite3_vtab** out, char**) {
    const auto* table = static_cast<const Table*>(aux);
    if (const int rc = sqlite3_declare_vtab(db, table->declare); rc != SQLITE_OK) return rc;
    auto* vtab = new VTab{};
    vtab->db = db;
    vtab->table = table;
    *out = &vtab->base;
    return SQLITE_OK;
}

int xDisconnect(sqlite3_vtab* vtab) {
    delete reinterpret_cast<VTab*>(vtab);
    return SQLITE_OK;
}

constexpr int kBySession = 1, kByOwner = 2;

int xBestIndex(sqlite3_vtab* vtab, sqlite3_index_info* info) {
    const Table& table = *reinterpret_cast<VTab*>(vtab)->table;
    int found[2] = {-1, -1};
    for (int i = 0; i < info->nConstraint; ++i) {
        const auto& c = info->aConstraint[i];
        if (c.usable && c.op == SQLITE_INDEX_CONSTRAINT_EQ && (c.iColumn == 0 || c.iColumn == 1)) found[c.iColumn] = i;
    }
    int argument = 0;
    info->idxNum = 0;
    for (int column = 0; column < 2; ++column) {
        if (found[column] < 0) continue;
        info->aConstraintUsage[found[column]].argvIndex = ++argument;
        info->idxNum |= column == 0 ? kBySession : kByOwner;
    }
    const bool oneOwner = (info->idxNum & kByOwner) && (table.ownerIsUnique || (info->idxNum & kBySession));
    if (oneOwner && info->nOrderBy == 1 && info->aOrderBy[0].iColumn == 2 && !info->aOrderBy[0].desc) info->orderByConsumed = 1;
    info->estimatedCost = oneOwner ? 1e4 : info->idxNum ? 1e6 : 1e9;
    info->estimatedRows = oneOwner ? 100'000 : info->idxNum ? 1'000'000 : 20'000'000;
    return SQLITE_OK;
}

int xOpen(sqlite3_vtab*, sqlite3_vtab_cursor** out) {
    auto* cursor = new Cursor{};
    *out = &cursor->base;
    return SQLITE_OK;
}

int xClose(sqlite3_vtab_cursor* base) {
    auto* c = reinterpret_cast<Cursor*>(base);
    finalizeCursor(*c);
    delete c;
    return SQLITE_OK;
}

int xFilter(sqlite3_vtab_cursor* base, int idxNum, const char*, int argc, sqlite3_value** argv) {
    auto& c = *reinterpret_cast<Cursor*>(base);
    auto* vtab = reinterpret_cast<VTab*>(base->pVtab);
    const Table& table = *vtab->table;
    finalizeCursor(c);
    c.haveBlock = c.haveRow = false;
    c.rowid = 0;
    std::string where;
    int argument = 0;
    if (idxNum & kBySession) where += " WHERE session_sid = ?" + std::to_string(++argument);
    if (idxNum & kByOwner) where += std::string(where.empty() ? " WHERE " : " AND ") + table.owner + " = ?" + std::to_string(++argument);
    const std::string order = std::string(" ORDER BY session_sid, ") + table.owner;
    std::string columns;
    for (const char* name : table.names) columns += std::string(", ") + name;
    const std::string blocks = std::string("SELECT session_sid, ") + table.owner + ", rows, data, first_seq FROM " + table.blocks + where +
                               order + ", first_seq;";
    const std::string rows = std::string("SELECT session_sid, ") + table.owner + columns + " FROM " + table.rows + where + order + ", seq;";
    for (const auto& [sql, statement] : {std::pair{&blocks, &c.blocks}, std::pair{&rows, &c.rows}}) {
        if (const int rc = sqlite3_prepare_v2(vtab->db, sql->c_str(), -1, statement, nullptr); rc != SQLITE_OK) return rc;
        for (int i = 0; i < argc; ++i) sqlite3_bind_value(*statement, i + 1, argv[i]);
    }
    if (const int rc = nextBlock(c); rc != SQLITE_OK) return rc;
    if (const int rc = nextRow(c); rc != SQLITE_OK) return rc;
    return choose(c);
}

int xNext(sqlite3_vtab_cursor* base) {
    auto& c = *reinterpret_cast<Cursor*>(base);
    ++c.rowid;
    if (c.fromBlock) {
        if (++c.at >= c.count)
            if (const int rc = nextBlock(c); rc != SQLITE_OK) return rc;
    } else if (const int rc = nextRow(c); rc != SQLITE_OK) {
        return rc;
    }
    return choose(c);
}

int xEof(sqlite3_vtab_cursor* base) {
    const auto& c = *reinterpret_cast<Cursor*>(base);
    return !c.haveBlock && !c.haveRow;
}

int xColumn(sqlite3_vtab_cursor* base, sqlite3_context* context, int column) {
    auto& c = *reinterpret_cast<Cursor*>(base);
    if (!c.fromBlock) {
        sqlite3_result_value(context, sqlite3_column_value(c.rows, column));
        return SQLITE_OK;
    }
    if (column < 2) {
        sqlite3_result_int64(context, sqlite3_column_int64(c.blocks, column));
        return SQLITE_OK;
    }
    const int index = column - 2;
    if (const int rc = need(c, index); rc != SQLITE_OK) return rc;
    const Column& values = c.columns[static_cast<std::size_t>(index)];
    if (!values.present[c.at]) {
        sqlite3_result_null(context);
        return SQLITE_OK;
    }
    switch (reinterpret_cast<VTab*>(base->pVtab)->table->kinds[static_cast<std::size_t>(index)]) {
        case Kind::Int: sqlite3_result_int64(context, values.ints[c.at]); break;
        case Kind::Real: sqlite3_result_double(context, values.reals[c.at]); break;
        case Kind::Text: {
            const std::string& text = values.texts[c.at];
            sqlite3_result_text(context, text.data(), static_cast<int>(text.size()), SQLITE_TRANSIENT);
            break;
        }
    }
    return SQLITE_OK;
}

int xRowid(sqlite3_vtab_cursor* base, sqlite3_int64* out) {
    *out = reinterpret_cast<Cursor*>(base)->rowid;
    return SQLITE_OK;
}

const sqlite3_module& module() {
    // No xCreate: the table exists on every connection without being created in the file.
    static const sqlite3_module m = [] {
        sqlite3_module out{};
        out.iVersion = 1;
        out.xConnect = xConnect;
        out.xBestIndex = xBestIndex;
        out.xDisconnect = xDisconnect;
        out.xOpen = xOpen;
        out.xClose = xClose;
        out.xFilter = xFilter;
        out.xNext = xNext;
        out.xEof = xEof;
        out.xColumn = xColumn;
        out.xRowid = xRowid;
        return out;
    }();
    return m;
}

}  // namespace

int registerTables(sqlite3* db) {
    for (const Table* table : {&frames(), &sensors()}) {
        const int rc = sqlite3_create_module_v2(db, table->view, &module(), const_cast<Table*>(table), nullptr);
        if (rc != SQLITE_OK) return rc;
    }
    return SQLITE_OK;
}

Result<std::int64_t> packSome(Connection& db, int maxBlocks) {
    int left = maxBlocks;
    LUDORIS_TRY(inFrames, packTable(db, frames(), left));
    std::int64_t packed = inFrames.value();
    if (packed == 0) {
        LUDORIS_TRY(inSensors, packTable(db, sensors(), left));
        packed = inSensors.value();
    }
    return packed;
}

namespace {

constexpr int kBlocksAtATime = 24;
constexpr std::int64_t kWorthReclaiming = 64 * 1024 * 1024;

Result<std::int64_t> fileBytes(Connection& db) {
    LUDORIS_TRY(pages, db.scalarInt("PRAGMA page_count;"));
    LUDORIS_TRY(size, db.scalarInt("PRAGMA page_size;"));
    return pages.value() * size.value();
}

}  // namespace

Result<CompactReport> compact(Store& store, std::stop_token stop) {
    CompactReport report;
    {
        auto guard = store.lock();
        LUDORIS_TRY(bytes, fileBytes(guard.db()));
        report.bytesBefore = report.bytesAfter = bytes.value();
    }
    while (!stop.stop_requested()) {
        std::int64_t packed = 0;
        {
            auto guard = store.lock();
            LUDORIS_TRY(tx, Transaction::begin(guard.db()));
            LUDORIS_TRY(some, packSome(guard.db(), kBlocksAtATime));
            packed = some.value();
            LUDORIS_CHECK(tx.value().commit());
        }
        if (packed == 0) break;
        report.rowsPacked += packed;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));   // let others have the store
    }
    if (stop.stop_requested()) return report;
    auto guard = store.lock();
    Connection& db = guard.db();
    LUDORIS_TRY(freePages, db.scalarInt("PRAGMA freelist_count;"));
    LUDORIS_TRY(pageSize, db.scalarInt("PRAGMA page_size;"));
    const std::int64_t freed = freePages.value() * pageSize.value();
    LUDORIS_TRY(bytes, fileBytes(db));
    // Free pages are reused by the next recordings; rewriting the file only pays when most of it is free.
    if (freed > kWorthReclaiming && freed * 2 > bytes.value()) {
        LUDORIS_CHECK(db.exec("VACUUM;"));
        LUDORIS_CHECK(db.exec("PRAGMA wal_checkpoint(TRUNCATE);"));
    }
    LUDORIS_TRY(after, fileBytes(db));
    report.bytesAfter = after.value();
    return report;
}

}  // namespace ludoris::storage::packed
