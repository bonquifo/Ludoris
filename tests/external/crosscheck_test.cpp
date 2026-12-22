// Cross-check tests. Every input is a synthetic series generated here; nothing is a measurement from a real capture.
#include "../metrics/metrics_test_support.h"

#include "../../src/analysis/crosscheck/crosscheck.h"
#include "../../src/platform/sha256.h"
#include "../../src/storage/store.h"
#include "../support/temp_dir.h"

#include <gtest/gtest.h>

#include <random>

namespace ludoris::analysis::crosscheck {
namespace {

using namespace ludoris::analysis::testing;
using ludoris::testing::TempDir;
using namespace ludoris::storage;

struct StoreEnv {
    TempDir dir{"crosscheck"};
    std::unique_ptr<Store> store;
    GameId game;
    StoreEnv() {
        auto s = Store::open(dir.path() / "data");
        EXPECT_TRUE(s.ok());
        store = std::move(s).value();
        GameRow r;
        r.profile.id = game = newId<GameTag>();
        r.profile.displayName = "Crosscheck test game";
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
    void addStream(const SessionId& session, FrameDomain domain, const std::string& swapchain, const std::vector<storage::FrameRow>& rows) {
        auto g = store->lock();
        StreamRow sr;
        sr.id = newUuid().toString();
        sr.swapchainKey = swapchain;
        sr.domain = domain;
        auto sid = capture_rows::insertStream(g.db(), session, sr);
        ASSERT_TRUE(sid.ok());
        auto ssid = sessions::sid(g.db(), session);
        ASSERT_TRUE(ssid.ok());
        for (const storage::FrameRow& f : rows) ASSERT_TRUE(capture_rows::insertFrame(g.db(), ssid.value(), sid.value(), f).ok());
    }
};

// A deterministic frame-time sequence: a mostly steady 8 ms with a recurring 30 ms stutter.
std::vector<double> sequence(std::size_t n, double base = 8.0, double stutter = 30.0) {
    std::vector<double> d;
    for (std::size_t i = 0; i < n; ++i) d.push_back(i % 50 == 49 ? stutter : base + (i % 7) * 0.05);
    return d;
}

external::TimedSeries timed(const std::vector<double>& d) {
    external::TimedSeries t;
    t.valuesMs = d;
    return t;
}

external::ExternalFrameLog logWith(const std::vector<double>& present, const std::vector<double>& displayed = {}) {
    external::ExternalFrameLog log;
    log.format = external::ExternalLogFormat::FrameView;
    external::ExternalFrameSeries s;
    s.key.processId = 4242;
    s.key.swapChainAddress = 0x1000;
    s.application = "game.exe";
    s.presents = present.size();
    s.appPresent = timed(present);
    s.displayed = timed(displayed);
    log.series.push_back(std::move(s));
    return log;
}

TEST(CrosscheckTest, IdenticalDurationsAgreeWithZeroDifference) {
    const auto d = sequence(600);
    auto cmp = compareDomain(FrameDomain::AppPresent, makeSeries(d, FrameDomain::AppPresent), timed(d));
    ASSERT_TRUE(cmp.ok());
    EXPECT_EQ(cmp.value().verdict, "agree");
    EXPECT_TRUE(cmp.value().sameWindowLikely);
    EXPECT_DOUBLE_EQ(*cmp.value().avgFps.differencePercent.value, 0.0);
    EXPECT_DOUBLE_EQ(*cmp.value().p99Ms.differencePercent.value, 0.0);
}

TEST(CrosscheckTest, ASmallDifferenceIsCloseAndALargeOneDiffers) {
    const auto base = sequence(600);
    std::vector<double> slightly, much;
    for (double v : base) {
        slightly.push_back(v * 1.04);   // 4 % slower
        much.push_back(v * 1.25);
    }
    auto close = compareDomain(FrameDomain::AppPresent, makeSeries(base, FrameDomain::AppPresent), timed(slightly));
    ASSERT_TRUE(close.ok());
    EXPECT_EQ(close.value().verdict, "close");
    auto farCmp = compareDomain(FrameDomain::AppPresent, makeSeries(base, FrameDomain::AppPresent), timed(much));
    ASSERT_TRUE(farCmp.ok());
    EXPECT_EQ(farCmp.value().verdict, "differ");
    // Ours is faster than a 25 % slower log: the sign of the difference says who is higher.
    EXPECT_GT(*farCmp.value().avgFps.differencePercent.value, 0.0);
}

TEST(CrosscheckTest, TooFewIntervalsIsNotComparableAndNeverZero) {
    const auto d = sequence(5);
    auto cmp = compareDomain(FrameDomain::AppPresent, makeSeries(d, FrameDomain::AppPresent), timed(d));
    ASSERT_TRUE(cmp.ok());
    EXPECT_EQ(cmp.value().verdict, "not_comparable");
    EXPECT_FALSE(cmp.value().low1PercentFps.differencePercent.hasValue());
    EXPECT_FALSE(cmp.value().low1PercentFps.differencePercent.value.has_value());   // unknown, not 0
}

TEST(CrosscheckTest, DifferentLengthsAreFlaggedAsIndicativeOnly) {
    const auto longer = sequence(1000);
    const auto shorter = sequence(300);
    auto cmp = compareDomain(FrameDomain::AppPresent, makeSeries(longer, FrameDomain::AppPresent), timed(shorter));
    ASSERT_TRUE(cmp.ok());
    EXPECT_FALSE(cmp.value().sameWindowLikely);
    bool noted = false;
    for (const auto& n : cmp.value().notes) noted = noted || n.find("only indicative") != std::string::npos;
    EXPECT_TRUE(noted);
}

TEST(CrosscheckTest, OneThousandFramesCompareTheLowsOnBothSidesWithTheSameConvention) {
    std::vector<double> d;
    for (int k = 1; k <= 1500; ++k) d.push_back(4.0 + k / 100.0);
    std::mt19937 rng(7);
    std::shuffle(d.begin(), d.end(), rng);
    auto cmp = compareDomain(FrameDomain::AppPresent, makeSeries(d, FrameDomain::AppPresent), timed(d));
    ASSERT_TRUE(cmp.ok());
    ASSERT_TRUE(cmp.value().low1PercentFps.differencePercent.hasValue());
    EXPECT_DOUBLE_EQ(*cmp.value().low1PercentFps.differencePercent.value, 0.0);
    EXPECT_EQ(cmp.value().ours.convention, "percentile_reciprocal");
    EXPECT_EQ(cmp.value().theirs.convention, "percentile_reciprocal");
}

TEST(CrosscheckSessionTest, ComparesEveryDomainBothSidesHaveAndNamesTheRest) {
    StoreEnv env;
    const SessionId session = env.addSession();
    const auto present = sequence(400);
    const auto displayed = sequence(380, 8.1);
    env.addStream(session, FrameDomain::AppPresent, "0x1000", makeRows(present));
    env.addStream(session, FrameDomain::Displayed, "0x1000", makeRows(displayed));
    env.addStream(session, FrameDomain::AppFrame, "0x1000", makeRows(sequence(400)));   // the external log has no app_frame
    const auto log = logWith(present, displayed);
    auto g = env.store->lock();
    auto r = crosscheckSession(g.db(), session, log);
    ASSERT_TRUE(r.ok());
    ASSERT_EQ(r.value().domains.size(), 2u);
    EXPECT_EQ(r.value().domains[0].domain, FrameDomain::AppPresent);
    EXPECT_EQ(r.value().domains[0].verdict, "agree");
    EXPECT_EQ(r.value().domains[1].domain, FrameDomain::Displayed);
    EXPECT_EQ(r.value().domains[1].verdict, "agree");
    ASSERT_EQ(r.value().domainsOnlyInOurs.size(), 1u);
    EXPECT_EQ(r.value().domainsOnlyInOurs[0], "app_frame");
    EXPECT_TRUE(r.value().domainsOnlyInTheirs.empty());
    EXPECT_EQ(r.value().externalFormat, "frameview");
    EXPECT_EQ(r.value().schema, "ludoris.crosscheck/1.0");
    ASSERT_FALSE(r.value().caveats.empty());
    EXPECT_NE(r.value().caveats[0].find("not ground truth"), std::string::npos);
}

TEST(CrosscheckSessionTest, PicksTheStreamWithTheMostPresentsAndHonoursAProcessId) {
    StoreEnv env;
    const SessionId session = env.addSession();
    const auto d = sequence(500);
    env.addStream(session, FrameDomain::AppPresent, "0x1000", makeRows(d));
    external::ExternalFrameLog log = logWith(sequence(60, 20.0));    // the small stream
    external::ExternalFrameSeries big;
    big.key.processId = 99;
    big.application = "other.exe";
    big.presents = 500;
    big.appPresent = timed(d);
    log.series.push_back(big);
    auto g = env.store->lock();
    auto byDefault = crosscheckSession(g.db(), session, log);
    ASSERT_TRUE(byDefault.ok());
    EXPECT_EQ(byDefault.value().domains.at(0).verdict, "agree");
    EXPECT_EQ(byDefault.value().externalApplicationLabel, "other.exe");
    CrosscheckOptions opt;
    opt.externalProcessId = 4242;   // the 60-frame stream
    auto chosen = crosscheckSession(g.db(), session, log, opt);
    ASSERT_TRUE(chosen.ok());
    EXPECT_NE(chosen.value().domains.at(0).verdict, "agree");
    opt.externalProcessId = 12345;
    auto missing = crosscheckSession(g.db(), session, log, opt);
    ASSERT_FALSE(missing.ok());
    EXPECT_EQ(missing.error().code, ErrorCode::NotFound);
}

TEST(CrosscheckSessionTest, SessionWithoutStreamsAndLogWithoutFramesAreErrors) {
    StoreEnv env;
    const SessionId empty = env.addSession();
    auto g = env.store->lock();
    auto noStreams = crosscheckSession(g.db(), empty, logWith(sequence(100)));
    ASSERT_FALSE(noStreams.ok());
    EXPECT_EQ(noStreams.error().code, ErrorCode::NotFound);
    external::ExternalFrameLog none;
    auto noFrames = crosscheckSession(g.db(), empty, none);
    ASSERT_FALSE(noFrames.ok());
    EXPECT_EQ(noFrames.error().code, ErrorCode::NotFound);
}

TEST(CrosscheckSessionTest, ResultJsonNeverContainsPathsOrUserNames) {
    StoreEnv env;
    const SessionId session = env.addSession();
    env.addStream(session, FrameDomain::AppPresent, "0x1000", makeRows(sequence(200)));
    auto g = env.store->lock();
    auto r = crosscheckSession(g.db(), session, logWith(sequence(200)));
    ASSERT_TRUE(r.ok());
    const std::string text = nlohmann::json(r.value()).dump();
    EXPECT_EQ(text.find(":\\"), std::string::npos);
    EXPECT_EQ(text.find("Users"), std::string::npos);
    EXPECT_NE(text.find("\"verdict\""), std::string::npos);
}

}  // namespace
}  // namespace ludoris::analysis::crosscheck
