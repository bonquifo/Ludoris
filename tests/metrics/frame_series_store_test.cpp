// Loader tests against a real SQLite store in a temporary directory (never the user's data root).
#include "metrics_test_support.h"

#include "../../src/platform/sha256.h"
#include "../../src/storage/store.h"
#include "../support/temp_dir.h"

#include <gtest/gtest.h>

#include <limits>
#include <random>

namespace ludoris::analysis {
namespace {

using namespace ludoris::analysis::testing;
using ludoris::testing::TempDir;
using namespace ludoris::storage;

struct StoreEnv {
    TempDir dir{"metrics"};
    std::unique_ptr<Store> store;
    GameId game;
    StoreEnv() {
        auto s = Store::open(dir.path() / "data");
        EXPECT_TRUE(s.ok());
        store = std::move(s).value();
        GameRow r;
        r.profile.id = game = newId<GameTag>();
        r.profile.displayName = "Metrics test game";
        r.profile.availability = Availability::PathNotSaved;
        r.profile.createdUtc = r.profile.updatedUtc = UtcMicros(1);
        r.pathIdentity = sha256Hex(r.profile.id.toString()).value();
        auto g = store->lock();
        EXPECT_TRUE(games::insert(g.db(), r).ok());
    }
    SessionId addSession() {
        SessionRow s;
        s.id = newId<SessionTag>();
        s.gameId = game;
        s.state = CaptureState::Completed;
        s.createdUtc = s.updatedUtc = UtcMicros(10);
        auto g = store->lock();
        EXPECT_TRUE(sessions::insert(g.db(), s).ok());
        return s.id;
    }
    std::int64_t addStream(const SessionId& session, FrameDomain domain, const std::string& swapchain, const std::vector<storage::FrameRow>& rows) {
        auto g = store->lock();
        StreamRow sr;
        sr.id = newUuid().toString();
        sr.swapchainKey = swapchain;
        sr.domain = domain;
        auto sid = capture_rows::insertStream(g.db(), session, sr);
        EXPECT_TRUE(sid.ok());
        auto ssid = sessions::sid(g.db(), session);
        EXPECT_TRUE(ssid.ok());
        for (const storage::FrameRow& f : rows) EXPECT_TRUE(capture_rows::insertFrame(g.db(), ssid.value(), sid.value(), f).ok());
        return sid.value();
    }
};

TEST(FrameSeriesStoreTest, LoadsOneStreamInSequenceOrderWithFlagsAndTypes) {
    StoreEnv env;
    const SessionId session = env.addSession();
    auto rows = makeRows({10, 20, 20, 50});
    rows[0].flags = kFrameFlagIncomplete;
    rows[2].displayResult = DisplayOutcome::Dropped;
    rows[3].frameType = FrameType::Generated;
    std::vector<storage::FrameRow> insertOrder = {rows[3], rows[1], rows[0], rows[2]};   // inserted out of order; the loader sorts by seq
    const std::int64_t sid = env.addStream(session, FrameDomain::AppFrame, "0x1", insertOrder);
    auto g = env.store->lock();
    auto loaded = loadFrameSeries(g.db(), session, sid, FrameDomain::AppFrame);
    ASSERT_TRUE(loaded.ok());
    const FrameSeries& s = loaded.value();
    EXPECT_EQ(s.domain(), FrameDomain::AppFrame);
    EXPECT_EQ(s.sessionId(), session.toString());
    EXPECT_EQ(s.streamSid(), sid);
    ASSERT_EQ(s.frames().size(), 4u);
    for (std::size_t i = 0; i < 4; ++i) {
        EXPECT_EQ(s.frames()[i].seq, static_cast<std::int64_t>(i));
        EXPECT_EQ(s.frames()[i].elapsedNs, rows[i].elapsedNs);
        EXPECT_DOUBLE_EQ(s.frames()[i].durationMs, rows[i].durationMs);
    }
    EXPECT_EQ(s.frames()[0].flags, kFrameFlagIncomplete);
    EXPECT_EQ(s.frames()[2].outcome, DisplayOutcome::Dropped);
    EXPECT_EQ(s.frames()[3].frameType, FrameType::Generated);
    auto m = computeFrameMetrics(s);
    ASSERT_TRUE(m.ok());
    EXPECT_EQ(m.value().excluded.at("incomplete_interval"), 1);
    EXPECT_EQ(m.value().excluded.at("frame_type_mismatch"), 1);
    EXPECT_EQ(m.value().eligibleCount, 2);
}

TEST(FrameSeriesStoreTest, StoredMetricsMatchTheNaiveRecomputationOnAShuffledThousandFrames) {
    StoreEnv env;
    const SessionId session = env.addSession();
    std::vector<double> d;
    for (int k = 1; k <= 1500; ++k) d.push_back(k / 8.0);
    std::mt19937 rng(1234);
    std::shuffle(d.begin(), d.end(), rng);
    const std::int64_t sid = env.addStream(session, FrameDomain::AppPresent, "0xabc", makeRows(d));
    auto g = env.store->lock();
    auto loaded = loadFrameSeries(g.db(), session, sid, FrameDomain::AppPresent);
    ASSERT_TRUE(loaded.ok());
    auto m = computeFrameMetrics(loaded.value());
    ASSERT_TRUE(m.ok());
    const NaiveStats n = naiveStats(d);
    EXPECT_EQ(m.value().eligibleCount, 1500);
    EXPECT_EQ(*m.value().p50Ms.value, n.p50);
    EXPECT_EQ(*m.value().p95Ms.value, n.p95);
    EXPECT_EQ(*m.value().p99Ms.value, n.p99);
    EXPECT_EQ(*m.value().p999Ms.value, n.p999);
    EXPECT_DOUBLE_EQ(*m.value().p99Ms.value, 1485 / 8.0);    // rank ceil(0.99 * 1500) = 1485
    EXPECT_DOUBLE_EQ(*m.value().p999Ms.value, 1499 / 8.0);   // rank ceil(1498.5) = 1499
    EXPECT_NEAR(*m.value().avgFps.value, n.avgFps, n.avgFps * 1e-12);
    EXPECT_TRUE(m.value().low01PercentFps.hasValue());
}

TEST(FrameSeriesStoreTest, StreamsAndDomainsStaySeparate) {
    StoreEnv env;
    const SessionId session = env.addSession();
    // Two swapchains of the same domain with different frame times, and a displayed stream of the same swapchain.
    const std::int64_t a = env.addStream(session, FrameDomain::AppFrame, "0xA", makeRows(std::vector<double>(300, 8.0)));
    const std::int64_t b = env.addStream(session, FrameDomain::AppFrame, "0xB", makeRows(std::vector<double>(300, 25.0)));
    auto displayed = makeRows(std::vector<double>(300, 16.0));
    for (auto& r : displayed) r.frameType = FrameType::Unknown;
    const std::int64_t c = env.addStream(session, FrameDomain::Displayed, "0xA", displayed);
    std::vector<storage::FrameRow> gen = makeRows(std::vector<double>(300, 4.0));
    for (auto& r : gen) r.frameType = FrameType::Generated;
    const std::int64_t e = env.addStream(session, FrameDomain::Generated, "0xA", gen);

    auto g = env.store->lock();
    auto fps = [&](std::int64_t sid, FrameDomain dom) {
        auto s = loadFrameSeries(g.db(), session, sid, dom);
        EXPECT_TRUE(s.ok());
        auto m = computeFrameMetrics(s.value());
        EXPECT_TRUE(m.ok());
        EXPECT_EQ(m.value().eligibleCount, 300);
        return *m.value().avgFps.value;
    };
    EXPECT_DOUBLE_EQ(fps(a, FrameDomain::AppFrame), 125.0);
    EXPECT_DOUBLE_EQ(fps(b, FrameDomain::AppFrame), 40.0);
    EXPECT_DOUBLE_EQ(fps(c, FrameDomain::Displayed), 62.5);
    EXPECT_DOUBLE_EQ(fps(e, FrameDomain::Generated), 250.0);

    // Asking for another domain of an existing stream yields no series, not a mixed one.
    EXPECT_FALSE(loadFrameSeries(g.db(), session, a, FrameDomain::Displayed).ok());
    EXPECT_FALSE(loadFrameSeries(g.db(), session, c, FrameDomain::AppFrame).ok());
    EXPECT_EQ(loadFrameSeries(g.db(), session, a, FrameDomain::Generated).error().code, ErrorCode::NotFound);
}

TEST(FrameSeriesStoreTest, AStreamOfAnotherSessionIsNotReadable) {
    StoreEnv env;
    const SessionId one = env.addSession();
    const SessionId two = env.addSession();
    const std::int64_t s1 = env.addStream(one, FrameDomain::AppFrame, "0x1", makeRows({10, 10, 10}));
    const std::int64_t s2 = env.addStream(two, FrameDomain::AppFrame, "0x1", makeRows({30, 30}));
    auto g = env.store->lock();
    EXPECT_FALSE(loadFrameSeries(g.db(), two, s1, FrameDomain::AppFrame).ok());
    EXPECT_FALSE(loadFrameSeries(g.db(), one, 9999, FrameDomain::AppFrame).ok());
    auto only2 = loadFrameSeries(g.db(), two, s2, FrameDomain::AppFrame);
    ASSERT_TRUE(only2.ok());
    EXPECT_EQ(only2.value().frames().size(), 2u);
}

TEST(FrameSeriesStoreTest, StoredZeroAndInfiniteDurationsAreExcludedNotZeroed) {
    StoreEnv env;
    const SessionId session = env.addSession();
    auto rows = makeRows({10, 0.0, 20, std::numeric_limits<double>::infinity(), 30});
    const std::int64_t sid = env.addStream(session, FrameDomain::AppFrame, "0x1", rows);
    auto g = env.store->lock();
    auto s = loadFrameSeries(g.db(), session, sid, FrameDomain::AppFrame);
    ASSERT_TRUE(s.ok());
    auto m = computeFrameMetrics(s.value());
    ASSERT_TRUE(m.ok());
    EXPECT_EQ(m.value().eligibleCount, 3);
    EXPECT_EQ(m.value().excluded.at("invalid_duration"), 2);
    EXPECT_DOUBLE_EQ(*m.value().maxMs.value, 30.0);
}

TEST(FrameSeriesStoreTest, SequenceGapAndRegressionInStoredRowsStartNewSegments) {
    StoreEnv env;
    const SessionId session = env.addSession();
    auto rows = makeRows(std::vector<double>(12, 10.0));
    for (auto& r : rows) {
        if (r.seq >= 8) r.seq += 3;               // three rows missing before seq 11
    }
    rows[5].elapsedNs = rows[3].elapsedNs - 1;    // a clock regression before row 5
    const std::int64_t sid = env.addStream(session, FrameDomain::AppFrame, "0x1", rows);
    auto g = env.store->lock();
    auto s = loadFrameSeries(g.db(), session, sid, FrameDomain::AppFrame);
    ASSERT_TRUE(s.ok());
    EXPECT_EQ(s.value().lostFrames(), 3);
    EXPECT_GE(s.value().timestampRegressions(), 1);
    EXPECT_EQ(s.value().segmentCount(), 3);
    auto m = computeFrameMetrics(s.value());
    ASSERT_TRUE(m.ok());
    EXPECT_EQ(m.value().excluded.at("crosses_gap"), 2);
    EXPECT_EQ(m.value().eligibleCount, 10);
}

TEST(FrameSeriesStoreTest, SeriesIsImmutableAndRepeatedLoadsAreIdentical) {
    StoreEnv env;
    const SessionId session = env.addSession();
    std::vector<double> d;
    for (int i = 0; i < 400; ++i) d.push_back(5.0 + (i * 37 % 91) / 3.0);
    const std::int64_t sid = env.addStream(session, FrameDomain::AppFrame, "0x1", makeRows(d));
    auto g = env.store->lock();
    auto a = loadFrameSeries(g.db(), session, sid, FrameDomain::AppFrame);
    auto b = loadFrameSeries(g.db(), session, sid, FrameDomain::AppFrame);
    ASSERT_TRUE(a.ok() && b.ok());
    EXPECT_EQ(nlohmann::json(computeFrameMetrics(a.value()).value()).dump(), nlohmann::json(computeFrameMetrics(b.value()).value()).dump());
    const FrameSeries& frozen = a.value();   // only const access exists; the type has no mutators
    EXPECT_EQ(frozen.frames().size(), 400u);
}

}  // namespace
}  // namespace ludoris::analysis
