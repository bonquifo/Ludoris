#include "../../src/storage/packed.h"
#include "../../src/platform/sha256.h"
#include "../../src/platform/uuid_gen.h"
#include "../support/temp_dir.h"

#include <gtest/gtest.h>

#include <bit>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

namespace ludoris::storage {
namespace {

using testing::TempDir;

constexpr std::int64_t kRows = 9000;   // more than two blocks

struct World {
    TempDir dir{"packed"};
    std::unique_ptr<Store> store;
    SessionId session;
    std::int64_t sid = 0;
    std::vector<std::int64_t> streams;   // app_frame, app_present

    World() {
        auto opened = Store::open(dir.path());
        EXPECT_TRUE(opened.ok());
        store = std::move(opened).value();
        auto g = store->lock();
        GameRow game;
        game.profile.id = newId<GameTag>();
        game.profile.displayName = "Packed";
        game.profile.availability = Availability::PathNotSaved;
        game.profile.createdUtc = game.profile.updatedUtc = UtcMicros(1);
        game.pathIdentity = sha256Hex(game.profile.id.toString()).value();
        EXPECT_TRUE(games::insert(g.db(), game).ok());
        SessionRow s;
        s.id = session = newId<SessionTag>();
        s.gameId = game.profile.id;
        s.state = CaptureState::Completed;
        s.createdUtc = s.updatedUtc = UtcMicros(1);
        EXPECT_TRUE(sessions::insert(g.db(), s).ok());
        sid = sessions::sid(g.db(), session).value();
        for (const auto domain : {FrameDomain::AppFrame, FrameDomain::AppPresent}) {
            StreamRow r;
            r.id = newUuid().toString();
            r.swapchainKey = "1:0x1";
            r.domain = domain;
            streams.push_back(capture_rows::insertStream(g.db(), session, r).value());
        }
        for (const std::int64_t channel : {1, 2}) {
            ChannelRow c;
            c.channelId = channel;
            c.entityId = "gpu";
            c.metric = channel == 1 ? "gpu.temperature" : "gpu.power";
            c.unit = "x";
            c.source = "nvml";
            EXPECT_TRUE(capture_rows::insertChannel(g.db(), sid, c).ok());
        }
    }
};

// Values chosen to need every way of storing a number: four decimals, single precision, full precision, -0.0, missing.
FrameRow frame(std::int64_t i, bool present) {
    FrameRow f;
    f.seq = i;
    f.elapsedNs = 1'000'000 + i * 5'000'000 + i % 7;
    f.qpcTicks = 9'000'000'000'000LL + i * 50'000;
    f.durationMs = static_cast<double>(50'000 + (i * 37) % 9000) / 10000.0;
    f.frameType = i % 100 == 0 ? FrameType::Application : FrameType::Unknown;
    f.displayResult = i % 500 == 3 ? DisplayOutcome::Dropped : DisplayOutcome::Displayed;
    f.cpuBusyMs = static_cast<double>(i % 1000) / 10000.0;
    f.cpuWaitMs = i % 3 == 0 ? std::optional<double>() : std::optional<double>(0.25);
    f.gpuBusyMs = 1.0 / static_cast<double>(i + 3);                    // full precision
    f.gpuWaitMs = i == 5 ? -0.0 : 0.0;
    f.flags = i % 2;
    if (!present) {
        f.untilDisplayedMs = static_cast<double>(static_cast<float>(13.971699f + static_cast<float>(i)));
        f.animationErrorMs = i % 2 ? static_cast<double>(-3.0702f) : static_cast<double>(1.1515f);
        f.hybridPresent = i % 11 == 0;
    }
    return f;
}

SensorRow sample(std::int64_t channel, std::int64_t i) {
    SensorRow s;
    s.channelId = channel;
    s.seq = i;
    s.startNs = i * 1'000'000'000;
    s.endNs = s.startNs + 1'000'000'000;
    s.status = i % 50 == 7 ? MetricStatus::Lost : MetricStatus::Ok;
    if (s.status == MetricStatus::Ok) s.value = static_cast<double>(channel * 100 + i % 40);
    else s.reason = "no reading";
    return s;
}

void write(World& w, bool packed) {
    auto g = w.store->lock();
    auto tx = Transaction::begin(g.db());
    ASSERT_TRUE(tx.ok());
    packed::Writer writer(g.db(), w.sid);
    for (std::int64_t i = 0; i < kRows; ++i) {
        for (std::size_t stream = 0; stream < 2; ++stream) {
            const FrameRow f = frame(i, stream == 1);
            ASSERT_TRUE((packed ? writer.add(w.streams[stream], f) : capture_rows::insertFrame(g.db(), w.sid, w.streams[stream], f)).ok());
        }
    }
    for (std::int64_t i = 0; i < 5000; ++i)
        for (const std::int64_t channel : {1, 2}) {
            const SensorRow s = sample(channel, i);
            ASSERT_TRUE((packed ? writer.add(s) : capture_rows::insertSensor(g.db(), w.sid, s)).ok());
        }
    ASSERT_TRUE(writer.finish().ok());
    ASSERT_TRUE(tx.value().commit().ok());
}

// Every column of every row, with real numbers written out bit for bit.
std::string dump(World& w, const std::string& sql) {
    auto g = w.store->lock();
    sqlite3_stmt* st = nullptr;
    EXPECT_EQ(sqlite3_prepare_v2(g.db().handle(), sql.c_str(), -1, &st, nullptr), SQLITE_OK) << sqlite3_errmsg(g.db().handle());
    std::string out;
    int rc = SQLITE_ROW;
    while ((rc = sqlite3_step(st)) == SQLITE_ROW) {
        for (int c = 0; c < sqlite3_column_count(st); ++c) {
            const int type = sqlite3_column_type(st, c);
            if (type == SQLITE_NULL) out += "null";
            else if (type == SQLITE_INTEGER) out += std::to_string(sqlite3_column_int64(st, c));
            else if (type == SQLITE_FLOAT) out += std::to_string(std::bit_cast<std::uint64_t>(sqlite3_column_double(st, c)));
            else out += reinterpret_cast<const char*>(sqlite3_column_text(st, c));
            out += ',';
        }
        out += '\n';
    }
    EXPECT_EQ(rc, SQLITE_DONE) << sqlite3_errmsg(g.db().handle());
    sqlite3_finalize(st);
    return out;
}

const std::string kAllFrames = "SELECT * FROM frame_intervals ORDER BY session_sid, stream_sid, seq;";
const std::string kAllSamples = "SELECT * FROM sensor_samples ORDER BY session_sid, channel_id, seq;";

std::int64_t scalar(World& w, const std::string& sql) {
    auto g = w.store->lock();
    const auto v = g.db().scalarInt(sql);
    EXPECT_TRUE(v.ok()) << (v.ok() ? "" : v.error().technicalDetail);
    return v.ok() ? v.value() : -1;
}

TEST(Packed, EveryValueComesBackBitForBit) {
    World stored, packedWorld;
    write(stored, false);
    write(packedWorld, true);
    EXPECT_EQ(scalar(packedWorld, "SELECT COUNT(*) FROM frame_rows;"), 0);
    EXPECT_EQ(scalar(packedWorld, "SELECT COUNT(*) FROM sensor_rows;"), 0);
    EXPECT_EQ(scalar(packedWorld, "SELECT COUNT(*) FROM frame_intervals;"), 2 * kRows);
    EXPECT_EQ(scalar(packedWorld, "SELECT COUNT(*) FROM sensor_samples;"), 10000);
    // Both worlds number their streams alike, so the whole tables can be compared as text.
    EXPECT_EQ(dump(packedWorld, kAllFrames), dump(stored, kAllFrames));
    EXPECT_EQ(dump(packedWorld, kAllSamples), dump(stored, kAllSamples));
}

TEST(Packed, PackingEarlierRecordingsChangesNoValueAndFreesSpace) {
    World w;
    write(w, false);
    const std::string frames = dump(w, kAllFrames), samples = dump(w, kAllSamples);
    const std::int64_t rowBytes = scalar(w, "SELECT COUNT(*) FROM frame_rows;") * 40;   // far below what a row takes

    const auto done = packed::compact(*w.store);
    ASSERT_TRUE(done) << done.error().technicalDetail;
    EXPECT_EQ(done.value().rowsPacked, 2 * kRows + 10000);
    EXPECT_EQ(scalar(w, "SELECT COUNT(*) FROM frame_rows;"), 0);
    EXPECT_EQ(scalar(w, "SELECT COUNT(*) FROM sensor_rows;"), 0);
    EXPECT_EQ(dump(w, kAllFrames), frames);
    EXPECT_EQ(dump(w, kAllSamples), samples);
    EXPECT_LT(scalar(w, "SELECT SUM(LENGTH(data)) FROM frame_chunks;"), rowBytes);

    const auto again = packed::compact(*w.store);
    ASSERT_TRUE(again);
    EXPECT_EQ(again.value().rowsPacked, 0);
}

TEST(Packed, APartlyPackedRecordingReadsAsOne) {
    World w;
    write(w, false);
    const std::string frames = dump(w, kAllFrames);
    {
        auto g = w.store->lock();
        auto tx = Transaction::begin(g.db());
        ASSERT_TRUE(tx.ok());
        ASSERT_TRUE(packed::packSome(g.db(), 3).ok());
        ASSERT_TRUE(tx.value().commit().ok());
    }
    EXPECT_GT(scalar(w, "SELECT COUNT(*) FROM frame_chunks;"), 0);
    EXPECT_GT(scalar(w, "SELECT COUNT(*) FROM frame_rows;"), 0);
    EXPECT_EQ(dump(w, kAllFrames), frames);
    const std::string one = "SELECT seq FROM frame_intervals WHERE stream_sid = " + std::to_string(w.streams[0]) + " ORDER BY seq;";
    std::string expected;
    for (std::int64_t i = 0; i < kRows; ++i) expected += std::to_string(i) + ",\n";
    EXPECT_EQ(dump(w, one), expected);
}

TEST(Packed, TheQueriesUsedOnRowsStillAnswer) {
    World w;
    write(w, true);
    const std::string stream = std::to_string(w.streams[1]);
    EXPECT_EQ(scalar(w, "SELECT COUNT(*) FROM frame_intervals WHERE stream_sid = " + stream + ";"), kRows);
    EXPECT_EQ(scalar(w, "SELECT COUNT(*) FROM session_streams s JOIN frame_intervals f ON f.stream_sid = s.sid "
                        "WHERE s.domain = 'app_present' AND f.display_result = 'dropped';"),
              18);
    EXPECT_EQ(scalar(w, "SELECT COUNT(*) FROM frame_intervals WHERE session_sid = " + std::to_string(w.sid) +
                            " AND ms_until_displayed IS NULL;"),
              kRows);
    EXPECT_EQ(scalar(w, "SELECT COUNT(*) FROM sensor_channels c JOIN sensor_samples s ON s.session_sid = c.session_sid AND "
                        "s.channel_id = c.channel_id WHERE c.metric = 'gpu.power' AND s.value IS NOT NULL;"),
              4900);
    EXPECT_EQ(scalar(w, "SELECT COUNT(*) FROM frame_intervals WHERE session_sid = 999;"), 0);
}

TEST(Packed, ValuesSeenTwiceAreStoredOnce) {
    World w;
    write(w, true);
    const auto bytes = [&](std::int64_t stream) {
        return scalar(w, "SELECT SUM(LENGTH(data)) FROM frame_chunks WHERE stream_sid = " + std::to_string(stream) + ";");
    };
    // The second stream shares all but three of its columns with the first, which it holds no values for.
    EXPECT_LT(bytes(w.streams[1]) * 4, bytes(w.streams[0]));
}

TEST(Packed, StreamsWithEqualTimesButOtherCountersKeepBoth) {
    World w;
    {
        auto g = w.store->lock();
        packed::Writer writer(g.db(), w.sid);
        for (std::int64_t i = 0; i < 100; ++i) {
            FrameRow f = frame(i, false);
            ASSERT_TRUE(writer.add(w.streams[0], f).ok());
            f.qpcTicks = *f.qpcTicks + 1234 + i * 3;
            ASSERT_TRUE(writer.add(w.streams[1], f).ok());
        }
        ASSERT_TRUE(writer.finish().ok());
    }
    for (std::size_t stream = 0; stream < 2; ++stream) {
        std::string expected;
        for (std::int64_t i = 0; i < 100; ++i) {
            const FrameRow f = frame(i, false);
            expected += std::to_string(f.elapsedNs) + "," + std::to_string(*f.qpcTicks + (stream ? 1234 + i * 3 : 0)) + ",\n";
        }
        EXPECT_EQ(dump(w, "SELECT elapsed_ns, qpc_ticks FROM frame_intervals WHERE stream_sid = " + std::to_string(w.streams[stream]) +
                              " ORDER BY seq;"),
                  expected);
    }
}

TEST(Packed, BlocksGoWithTheirRecordingAndAreReadableReadOnly) {
    World w;
    write(w, true);
    {
        auto readOnly = Store::open(w.dir.path(), OpenMode::ReadOnlyExisting);
        ASSERT_TRUE(readOnly.ok()) << readOnly.error().technicalDetail;
        auto g = readOnly.value()->lock();
        EXPECT_EQ(g.db().scalarInt("SELECT SUM(seq) FROM frame_intervals;").value(), kRows * (kRows - 1));
    }
    {
        auto g = w.store->lock();
        ASSERT_TRUE(g.db().exec("DELETE FROM sessions;").ok());
    }
    EXPECT_EQ(scalar(w, "SELECT COUNT(*) FROM frame_chunks;"), 0);
    EXPECT_EQ(scalar(w, "SELECT COUNT(*) FROM sensor_chunks;"), 0);
}

TEST(Packed, ADamagedBlockIsAnErrorNotWrongNumbers) {
    World w;
    write(w, true);
    auto g = w.store->lock();
    ASSERT_TRUE(g.db().exec("UPDATE frame_chunks SET data = substr(data, 1, length(data) / 2);").ok());
    EXPECT_FALSE(g.db().scalarInt("SELECT SUM(elapsed_ns) FROM frame_intervals;").ok());
}

TEST(Packed, RowsThatBreakTheRulesAreRefused) {
    World w;
    auto g = w.store->lock();
    packed::Writer writer(g.db(), w.sid);
    SensorRow s = sample(1, 0);
    s.value.reset();
    EXPECT_FALSE(writer.add(s).ok()) << "ok needs a value";
    FrameRow f = frame(0, true);
    f.durationMs = -1;
    EXPECT_FALSE(writer.add(w.streams[0], f).ok());
}

}  // namespace
}  // namespace ludoris::storage
