#include "metrics_test_support.h"

#include <gtest/gtest.h>

#include <limits>

namespace ludoris::analysis {
namespace {

using namespace ludoris::analysis::testing;

constexpr double kInf = std::numeric_limits<double>::infinity();
constexpr double kNan = std::numeric_limits<double>::quiet_NaN();

HitchReport detect(const FrameSeries& s, HitchConfig c = {}) {
    auto r = detectHitches(s, c);
    EXPECT_TRUE(r.ok());
    return r.value();
}

HitchConfig target(double fps) {
    HitchConfig c;
    c.targetFps = fps;
    return c;
}

std::vector<double> flat(std::size_t n, double ms) { return std::vector<double>(n, ms); }

// Independent neighbour count: eligible frames of the same segment within +-1 s (inclusive), excluding frame `idx`.
std::int64_t naiveContext(const FrameSeries& s, std::size_t idx) {
    std::int64_t n = 0;
    const auto& f = s.frames();
    for (std::size_t k = 0; k < f.size(); ++k) {
        if (k == idx || f[k].segment != f[idx].segment || exclusionReason(f[k], s.domain())) continue;
        const std::int64_t dt = f[k].elapsedNs > f[idx].elapsedNs ? f[k].elapsedNs - f[idx].elapsedNs : f[idx].elapsedNs - f[k].elapsedNs;
        if (dt <= 1'000'000'000) ++n;
    }
    return n;
}

TEST(HitchTest, SingleHitchAtKnownPosition) {
    std::vector<double> d = flat(600, 1000.0 / 60.0);
    d[300] = 80.0;
    const FrameSeries s = makeSeries(d);
    const HitchReport r = detect(s, target(60.0));
    EXPECT_EQ(r.algorithm, "hitch/1.0.0");
    ASSERT_EQ(r.events.size(), 1u);
    EXPECT_EQ(r.hitchFrames, 1);
    const HitchEvent& e = r.events[0];
    EXPECT_EQ(e.detector, "hitch/1.0.0");
    EXPECT_EQ(e.frameCount, 1);
    EXPECT_EQ(e.peakSeq, 300);
    EXPECT_DOUBLE_EQ(e.peakMs, 80.0);
    EXPECT_EQ(e.peakNs, s.frames()[300].elapsedNs);
    EXPECT_EQ(e.endNs, s.frames()[300].elapsedNs);
    EXPECT_EQ(e.startNs, s.frames()[300].elapsedNs - toNs(80.0));
    EXPECT_FALSE(e.lowContext);
    ASSERT_TRUE(e.baselineMs.has_value());
    EXPECT_NEAR(*e.baselineMs, 1000.0 / 60.0, 1e-9);
    EXPECT_NEAR(e.excessMs, 80.0 - 1000.0 / 60.0, 1e-9);
    ASSERT_EQ(e.evidence.size(), 1u);
    EXPECT_EQ(e.evidence[0].seq, 300);
    EXPECT_EQ(e.evidence[0].contextFrames, naiveContext(s, 300));   // +-1 s, current frame excluded
    EXPECT_GT(e.evidence[0].contextFrames, 100);
    EXPECT_NEAR(e.evidence[0].thresholdMs, 2.0 * 1000.0 / 60.0, 1e-9);   // 2*median beats 1.5*budget and 25 ms
    EXPECT_NEAR(*e.evidence[0].madMs, 0.0, 1e-9);
}

TEST(HitchTest, ContextWindowIsPlusMinusOneSecondInclusiveAndExcludesTheFrame) {
    std::vector<double> d = flat(500, 10.0);   // timestamps are exact multiples of 10 ms
    d[250] = 200.0;
    const FrameSeries s = makeSeries(d);
    const HitchReport r = detect(s);
    ASSERT_EQ(r.events.size(), 1u);
    EXPECT_EQ(r.events[0].evidence[0].contextFrames, naiveContext(s, 250));
    // A frame exactly 1 s after the hitch timestamp lies on the boundary and is inside the window (inclusive).
    const std::int64_t t = s.frames()[250].elapsedNs;
    bool onBoundary = false;
    for (const auto& f : s.frames()) onBoundary = onBoundary || f.elapsedNs == t + 1'000'000'000;
    EXPECT_TRUE(onBoundary);
    EXPECT_EQ(r.events[0].evidence[0].contextFrames, 81 + 100);   // 100 frames after (the last at +1 s), 81 before the 200 ms hitch interval
}

TEST(HitchTest, MedianExcludesTheCurrentFrame) {
    // Neighbours: 5 x 10 ms and 5 x 11 ms (median 10.5). With the current 100 ms frame included the median would be 11.
    const FrameSeries s = makeSeries({10, 10, 10, 10, 10, 100, 11, 11, 11, 11, 11});
    const HitchReport r = detect(s);
    const HitchEvent* ev = nullptr;
    for (const auto& e : r.events) {
        for (const auto& x : e.evidence) {
            if (x.seq == 5) ev = &e;
        }
    }
    ASSERT_NE(ev, nullptr);
    const HitchFrameEvidence& x = *std::find_if(ev->evidence.begin(), ev->evidence.end(), [](const auto& f) { return f.seq == 5; });
    EXPECT_EQ(x.contextFrames, 10);
    EXPECT_FALSE(x.lowContext);
    EXPECT_DOUBLE_EQ(*x.baselineMs, 10.5);
}

TEST(HitchTest, SingleFrameHitchIsKeptAndShortSlowFramesAreNot) {
    std::vector<double> d = flat(400, 10.0);
    d[100] = 24.99;   // below the 25 ms floor
    d[200] = 25.0;    // exactly the floor: counts (>=); the dispersion limit is 10 + 3 * 0.5 = 11.5
    const HitchReport r = detect(makeSeries(d));
    ASSERT_EQ(r.events.size(), 1u);
    EXPECT_EQ(r.events[0].peakSeq, 200);
    EXPECT_DOUBLE_EQ(r.events[0].evidence[0].thresholdMs, 25.0);
    EXPECT_DOUBLE_EQ(*r.events[0].evidence[0].dispersionLimitMs, 11.5);
}

TEST(HitchTest, TwoTimesMedianAndBudgetTermsRaiseTheThreshold) {
    std::vector<double> d = flat(600, 1000.0 / 60.0);
    d[100] = 30.0;   // above 1.5*budget = 25 ms but below 2*median = 33.3 ms
    d[300] = 34.0;   // above 2*median
    const HitchReport r = detect(makeSeries(d), target(60.0));
    ASSERT_EQ(r.events.size(), 1u);
    EXPECT_EQ(r.events[0].peakSeq, 300);

    // 1.5*budget can dominate: at a 20 fps target the budget is 50 ms, so 1.5*budget = 75 ms.
    std::vector<double> slow = flat(600, 10.0);
    slow[200] = 70.0;
    slow[400] = 76.0;
    const HitchReport r2 = detect(makeSeries(slow), target(20.0));
    ASSERT_EQ(r2.events.size(), 1u);
    EXPECT_EQ(r2.events[0].peakSeq, 400);
    EXPECT_DOUBLE_EQ(r2.events[0].evidence[0].thresholdMs, 75.0);
    // Without a target the budget term is omitted and both are hitches.
    EXPECT_EQ(detect(makeSeries(slow)).events.size(), 2u);
}

TEST(HitchTest, RobustDispersionRaisesTheBarInNoisyContext) {
    // Cycling 20/40/60 ms: median 40, MAD 20. 2*median = 80 but median + 3*MAD = 100.
    std::vector<double> d;
    for (int i = 0; i < 300; ++i) d.push_back(20.0 + 20.0 * (i % 3));
    std::vector<double> a = d, b = d, c = d;
    a[150] = 90.0;    // passes 2*median, fails the dispersion limit
    b[150] = 100.0;   // equal to the limit: the comparison is strict, not a hitch
    c[150] = 101.0;
    EXPECT_TRUE(detect(makeSeries(a)).events.empty());
    EXPECT_TRUE(detect(makeSeries(b)).events.empty());
    const HitchReport r = detect(makeSeries(c));
    ASSERT_EQ(r.events.size(), 1u);
    EXPECT_EQ(r.events[0].peakSeq, 150);
    EXPECT_DOUBLE_EQ(*r.events[0].evidence[0].baselineMs, 40.0);
    EXPECT_DOUBLE_EQ(*r.events[0].evidence[0].madMs, 20.0);
    EXPECT_DOUBLE_EQ(*r.events[0].evidence[0].dispersionLimitMs, 100.0);
}

// Hitch frames of 40 ms separated by `fillers` frames of 10 ms. The gap between the hitch intervals is fillers * 10 ms.
std::vector<double> twoHitches(int fillers) {
    std::vector<double> d = flat(300, 10.0);
    d.push_back(40.0);
    for (int i = 0; i < fillers; ++i) d.push_back(10.0);
    d.push_back(40.0);
    for (int i = 0; i < 300; ++i) d.push_back(10.0);
    return d;
}

TEST(HitchTest, CloseEventsAreMergedAtOrAboveOneHundredMillisecondsTheyAreSeparate) {
    const HitchReport near = detect(makeSeries(twoHitches(5)));   // 50 ms apart
    ASSERT_EQ(near.events.size(), 1u);
    EXPECT_EQ(near.events[0].frameCount, 2);
    EXPECT_EQ(near.hitchFrames, 2);
    EXPECT_EQ(near.events[0].evidence.size(), 2u);
    EXPECT_DOUBLE_EQ(near.events[0].excessMs, 2 * (40.0 - 10.0));

    const FrameSeries s = makeSeries(twoHitches(5));
    EXPECT_EQ(near.events[0].startNs, s.frames()[300].elapsedNs - toNs(40.0));
    EXPECT_EQ(near.events[0].endNs, s.frames()[306].elapsedNs);

    EXPECT_EQ(detect(makeSeries(twoHitches(9))).events.size(), 1u);    // 90 ms
    EXPECT_EQ(detect(makeSeries(twoHitches(10))).events.size(), 2u);   // exactly 100 ms is not "closer than"
    EXPECT_EQ(detect(makeSeries(twoHitches(15))).events.size(), 2u);   // 150 ms
}

TEST(HitchTest, ConsecutiveSpikesFormOneEventWithTheLargestAsPeak) {
    std::vector<double> d = flat(500, 10.0);
    d[250] = 40.0;
    d[251] = 90.0;
    d[252] = 60.0;
    const HitchReport r = detect(makeSeries(d));
    ASSERT_EQ(r.events.size(), 1u);
    const HitchEvent& e = r.events[0];
    EXPECT_EQ(e.frameCount, 3);
    EXPECT_EQ(e.peakSeq, 251);
    EXPECT_DOUBLE_EQ(e.peakMs, 90.0);
    EXPECT_DOUBLE_EQ(e.excessMs, (40.0 - 10.0) + (90.0 - 10.0) + (60.0 - 10.0));
}

TEST(HitchTest, EventsKeepTimeOrderAndAreCounted) {
    std::vector<double> d = flat(2000, 10.0);
    for (int k : {200, 700, 1300, 1800}) d[static_cast<std::size_t>(k)] = 120.0;
    const HitchReport r = detect(makeSeries(d));
    ASSERT_EQ(r.events.size(), 4u);
    const int expected[] = {200, 700, 1300, 1800};
    for (std::size_t i = 0; i < 4; ++i) {
        EXPECT_EQ(r.events[i].peakSeq, expected[i]);
        if (i > 0) EXPECT_GT(r.events[i].startNs, r.events[i - 1].endNs);
    }
}

TEST(HitchTest, TargetMissesAreDistinctFromHitches) {
    std::vector<double> d = flat(600, 1000.0 / 60.0);
    for (int k = 50; k < 600; k += 50) d[static_cast<std::size_t>(k)] = 22.0;   // 11 misses of a 16.7 ms budget, never a hitch
    d[333] = 90.0;                                                              // one real hitch (also over budget)
    const HitchReport r = detect(makeSeries(d), target(60.0));
    ASSERT_EQ(r.events.size(), 1u);
    EXPECT_EQ(r.events[0].peakSeq, 333);
    ASSERT_TRUE(r.targetMisses.has_value());
    EXPECT_EQ(r.targetMisses->framesOver, 12);
    EXPECT_DOUBLE_EQ(r.targetMisses->durationOverMs, 11 * 22.0 + 90.0);
    EXPECT_DOUBLE_EQ(r.targetMisses->frameShare, 12.0 / 600.0);
    EXPECT_DOUBLE_EQ(r.targetMisses->budgetMs, 1000.0 / 60.0);
    // No target: no target-miss summary at all.
    EXPECT_FALSE(detect(makeSeries(d)).targetMisses.has_value());
}

TEST(HitchTest, LowContextUsesTheBudgetAndIsFlagged) {
    // 5 neighbours is fewer than the 10 required.
    const FrameSeries s = makeSeries({16.667, 16.667, 16.667, 16.667, 16.667, 100.0});
    const HitchReport r = detect(s, target(60.0));
    ASSERT_EQ(r.events.size(), 1u);
    const HitchEvent& e = r.events[0];
    EXPECT_TRUE(e.lowContext);
    EXPECT_TRUE(e.evidence[0].lowContext);
    EXPECT_EQ(e.evidence[0].contextFrames, 5);
    EXPECT_DOUBLE_EQ(*e.baselineMs, 1000.0 / 60.0);
    EXPECT_DOUBLE_EQ(*e.evidence[0].madMs, 0.0);
    EXPECT_NEAR(e.evidence[0].thresholdMs, 2.0 * 1000.0 / 60.0, 1e-9);
    EXPECT_NEAR(*e.evidence[0].dispersionLimitMs, 1000.0 / 60.0 + 1.5, 1e-9);
    // A 30 ms frame is below 2 * budget: not a hitch even in low context.
    EXPECT_TRUE(detect(makeSeries({16.667, 16.667, 16.667, 30.0}), target(60.0)).events.empty());
}

TEST(HitchTest, LowContextWithoutTargetFallsBackToTheAbsoluteFloorWithNullBaseline) {
    const HitchReport r = detect(makeSeries({10, 10, 10, 30}));
    ASSERT_EQ(r.events.size(), 1u);
    EXPECT_TRUE(r.events[0].lowContext);
    EXPECT_FALSE(r.events[0].baselineMs.has_value());
    EXPECT_FALSE(r.events[0].evidence[0].dispersionLimitMs.has_value());
    EXPECT_DOUBLE_EQ(r.events[0].excessMs, 30.0);
    EXPECT_TRUE(detect(makeSeries({10, 10, 10, 24.0})).events.empty());
    const nlohmann::json j = r;
    EXPECT_TRUE(j.at("events").at(0).at("baseline_ms").is_null());
    EXPECT_TRUE(j.at("target_misses").is_null());
}

TEST(HitchTest, ContextNeverCrossesASegmentGap) {
    // Segment A runs at 10 ms, segment B (after a restart) at 40 ms. A 100 ms frame early in B is judged against B only,
    // although many A frames lie within a second of it.
    std::vector<double> d = flat(100, 10.0);
    const std::size_t bStart = d.size();
    for (int i = 0; i < 4; ++i) d.push_back(40.0);
    d.push_back(100.0);
    for (int i = 0; i < 30; ++i) d.push_back(40.0);
    auto rows = makeRows(d);
    rows[bStart].flags |= kFrameFlagGapBefore;
    const FrameSeries s = FrameSeries::build(FrameDomain::AppFrame, rows);
    ASSERT_EQ(s.segmentCount(), 2);
    const HitchReport r = detect(s);
    const std::size_t hitIdx = bStart + 4;
    const HitchEvent* ev = nullptr;
    for (const auto& e : r.events) {
        if (e.peakSeq == static_cast<std::int64_t>(hitIdx)) ev = &e;
    }
    ASSERT_NE(ev, nullptr);
    EXPECT_DOUBLE_EQ(*ev->baselineMs, 40.0);
    EXPECT_EQ(ev->evidence[0].contextFrames, naiveContext(s, hitIdx));
    EXPECT_FALSE(ev->lowContext);
    // Sanity: frames of segment A really are within a second, so a leaky implementation would have lowered the baseline.
    int near = 0;
    for (std::size_t k = 0; k < bStart; ++k) {
        if (s.frames()[hitIdx].elapsedNs - s.frames()[k].elapsedNs <= 1'000'000'000) ++near;
    }
    EXPECT_GT(near, 50);
}

TEST(HitchTest, EventsOnEitherSideOfAGapAreNotMerged) {
    // Two spikes 10 ms apart in time, but a restart sits between them.
    std::vector<double> d = flat(300, 10.0);
    d.push_back(60.0);   // 300
    d.push_back(10.0);   // 301 starts the new segment (and crosses the gap)
    d.push_back(60.0);   // 302
    auto fill = flat(300, 10.0);
    d.insert(d.end(), fill.begin(), fill.end());
    auto rows = makeRows(d);
    rows[301].flags |= kFrameFlagGapBefore;
    const FrameSeries s = FrameSeries::build(FrameDomain::AppFrame, rows);
    const HitchReport r = detect(s);
    ASSERT_EQ(r.events.size(), 2u);
    EXPECT_EQ(r.events[0].peakSeq, 300);
    EXPECT_EQ(r.events[1].peakSeq, 302);
    EXPECT_EQ(r.events[0].frameCount, 1);
    EXPECT_EQ(r.events[1].frameCount, 1);
    // Without the gap the same two spikes are one event.
    EXPECT_EQ(detect(makeSeries(d)).events.size(), 1u);
}

TEST(HitchTest, InvalidDurationsNeverBecomeHitchesButGenuineStallsDo) {
    std::vector<double> d = flat(400, 10.0);
    d[100] = kInf;
    d[150] = kNan;
    d[200] = -50.0;
    d[250] = 0.0;
    d[300] = 5000.0;   // a genuine 5 s stall
    const HitchReport r = detect(makeSeries(d));
    ASSERT_EQ(r.events.size(), 1u);
    EXPECT_EQ(r.events[0].peakSeq, 300);
    EXPECT_DOUBLE_EQ(r.events[0].peakMs, 5000.0);
    EXPECT_EQ(r.eligibleFrames, 396);
}

TEST(HitchTest, WindowRestrictsDetection) {
    std::vector<double> d = flat(1000, 10.0);
    d[200] = 100.0;
    d[800] = 100.0;
    const FrameSeries s = makeSeries(d);
    HitchConfig c;
    c.window = SelectionWindow{5000 * kMs, 10000 * kMs};
    const HitchReport r = detect(s, c);
    ASSERT_EQ(r.events.size(), 1u);
    EXPECT_EQ(r.events[0].peakSeq, 800);
}

TEST(HitchTest, EmptyAndInvalidInputs) {
    EXPECT_TRUE(detect(makeSeries({})).events.empty());
    EXPECT_TRUE(detect(makeSeries({kNan, 0.0})).events.empty());
    HitchConfig bad;
    bad.targetFps = 0.0;
    EXPECT_FALSE(detectHitches(makeSeries({10, 10}), bad).ok());
    bad.targetFps = -60.0;
    EXPECT_FALSE(detectHitches(makeSeries({10, 10}), bad).ok());
}

TEST(HitchTest, DeterministicAcrossRuns) {
    std::vector<double> d = flat(1500, 1000.0 / 144.0);
    for (int k : {100, 500, 900, 903}) d[static_cast<std::size_t>(k)] = 55.0;
    const FrameSeries s = makeSeries(d);
    const std::string a = nlohmann::json(detect(s, target(144.0))).dump();
    const std::string b = nlohmann::json(detect(s, target(144.0))).dump();
    EXPECT_EQ(a, b);
    EXPECT_EQ(nlohmann::json::parse(a).at("algorithm"), "hitch/1.0.0");
}

}  // namespace
}  // namespace ludoris::analysis
