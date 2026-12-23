#include "metrics_test_support.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <limits>
#include <random>

namespace ludoris::analysis {
namespace {

using namespace ludoris::analysis::testing;

constexpr double kInf = std::numeric_limits<double>::infinity();
constexpr double kNan = std::numeric_limits<double>::quiet_NaN();

FrameMetrics metricsOf(const FrameSeries& s, MetricsOptions o = {}) {
    auto r = computeFrameMetrics(s, o);
    EXPECT_TRUE(r.ok());
    return r.value();
}

void expectMatchesNaive(const FrameMetrics& m, const std::vector<double>& valid) {
    const NaiveStats n = naiveStats(valid);
    EXPECT_EQ(m.eligibleCount, static_cast<std::int64_t>(valid.size()));
    ASSERT_TRUE(m.avgFps.hasValue());
    EXPECT_NEAR(*m.avgFps.value, n.avgFps, n.avgFps * 1e-12);
    EXPECT_NEAR(*m.activeSeconds.value, n.sum / 1000.0, n.sum * 1e-12);
    EXPECT_EQ(*m.p50Ms.value, n.p50);
    EXPECT_EQ(*m.p95Ms.value, n.p95);
    EXPECT_EQ(*m.p99Ms.value, n.p99);
    EXPECT_EQ(*m.p999Ms.value, n.p999);
    EXPECT_EQ(*m.minMs.value, n.minMs);
    EXPECT_EQ(*m.maxMs.value, n.maxMs);
}

TEST(FrameMetricsTest, SpecFixtureTenTwentyTwentyFifty) {
    const FrameMetrics m = metricsOf(makeSeries({10, 20, 20, 50}));
    EXPECT_EQ(m.algorithm, "metrics/1.0.0");
    EXPECT_EQ(m.convention, "percentile_reciprocal");
    EXPECT_EQ(m.eligibleCount, 4);
    EXPECT_DOUBLE_EQ(*m.avgFps.value, 40.0);
    EXPECT_DOUBLE_EQ(*m.activeSeconds.value, 0.1);
    EXPECT_DOUBLE_EQ(*m.p50Ms.value, 20.0);
    EXPECT_DOUBLE_EQ(*m.p95Ms.value, 50.0);
    EXPECT_DOUBLE_EQ(*m.p99Ms.value, 50.0);
    EXPECT_DOUBLE_EQ(*m.minMs.value, 10.0);
    EXPECT_DOUBLE_EQ(*m.maxMs.value, 50.0);
    // 1% low and 0.1% low are Unknown under the minimum count: null value, explicit status, never 0.
    EXPECT_FALSE(m.low1PercentFps.value.has_value());
    EXPECT_NE(m.low1PercentFps.status, MetricStatus::Ok);
    EXPECT_FALSE(m.low01PercentFps.value.has_value());
    EXPECT_NE(m.low01PercentFps.status, MetricStatus::Ok);
    EXPECT_EQ(m.quality, "low_sample");
    EXPECT_DOUBLE_EQ(*m.coverage.value, 1.0);
    EXPECT_FALSE(m.coverageInconsistent);
}

TEST(FrameMetricsTest, JsonCarriesConventionAndNullForUnknown) {
    const nlohmann::json j = metricsOf(makeSeries({10, 20, 20, 50}));
    EXPECT_EQ(j.at("convention"), "percentile_reciprocal");
    EXPECT_EQ(j.at("algorithm"), "metrics/1.0.0");
    EXPECT_TRUE(j.at("low_1pct_fps").at("value").is_null());
    EXPECT_EQ(j.at("low_1pct_fps").at("status"), "unsupported");
    EXPECT_TRUE(j.at("low_1pct_fps").at("reason").get<std::string>().find("insufficient_sample") != std::string::npos);
    EXPECT_DOUBLE_EQ(j.at("avg_fps").at("value").get<double>(), 40.0);
}

TEST(FrameMetricsTest, ShuffledFixtureOfTwoThousandFramesHasExactRanks) {
    // d = k / 10 ms for k = 1..2000, shuffled deterministically. Sorted rank r holds r/10.
    std::vector<double> d;
    for (int k = 1; k <= 2000; ++k) d.push_back(k / 10.0);
    std::mt19937 rng(20261222);
    std::shuffle(d.begin(), d.end(), rng);
    const FrameMetrics m = metricsOf(makeSeries(d));
    EXPECT_EQ(m.eligibleCount, 2000);
    EXPECT_DOUBLE_EQ(*m.p50Ms.value, 1000 / 10.0);    // rank ceil(0.5 * 2000) = 1000
    EXPECT_DOUBLE_EQ(*m.p95Ms.value, 1900 / 10.0);    // rank 1900
    EXPECT_DOUBLE_EQ(*m.p99Ms.value, 1980 / 10.0);    // rank 1980
    EXPECT_DOUBLE_EQ(*m.p999Ms.value, 1998 / 10.0);   // rank ceil(1998.0) = 1998
    EXPECT_DOUBLE_EQ(*m.minMs.value, 0.1);
    EXPECT_DOUBLE_EQ(*m.maxMs.value, 200.0);
    ASSERT_TRUE(m.low1PercentFps.hasValue());
    ASSERT_TRUE(m.low01PercentFps.hasValue());
    EXPECT_DOUBLE_EQ(*m.low1PercentFps.value, 1000.0 / 198.0);
    EXPECT_DOUBLE_EQ(*m.low01PercentFps.value, 1000.0 / 199.8);
    EXPECT_EQ(m.quality, "ok");
    expectMatchesNaive(m, d);
}

TEST(FrameMetricsTest, RankBoundariesAtExactCounts) {
    // n = 1000 values 1..1000 ms: ceil(0.999 * 1000) = 999 exactly; a floating-point product would round it up to 1000.
    std::vector<double> d1000;
    for (int k = 1; k <= 1000; ++k) d1000.push_back(k);
    std::mt19937 rng(7);
    std::shuffle(d1000.begin(), d1000.end(), rng);
    const FrameMetrics m1000 = metricsOf(makeSeries(d1000));
    EXPECT_DOUBLE_EQ(*m1000.p999Ms.value, 999.0);
    EXPECT_DOUBLE_EQ(*m1000.p99Ms.value, 990.0);
    EXPECT_DOUBLE_EQ(*m1000.p95Ms.value, 950.0);
    EXPECT_DOUBLE_EQ(*m1000.p50Ms.value, 500.0);
    EXPECT_TRUE(m1000.low01PercentFps.hasValue());
    EXPECT_DOUBLE_EQ(*m1000.low01PercentFps.value, 1000.0 / 999.0);
    expectMatchesNaive(m1000, d1000);

    std::vector<double> d999(d1000.begin(), d1000.begin() + 999);
    const FrameMetrics m999 = metricsOf(makeSeries(d999));
    EXPECT_FALSE(m999.low01PercentFps.value.has_value());
    EXPECT_TRUE(m999.low1PercentFps.hasValue());
    EXPECT_EQ(m999.quality, "limited_tail");
    expectMatchesNaive(m999, d999);

    std::vector<double> d100;
    for (int k = 1; k <= 100; ++k) d100.push_back(k);
    const FrameMetrics m100 = metricsOf(makeSeries(d100));
    EXPECT_DOUBLE_EQ(*m100.p99Ms.value, 99.0);
    EXPECT_TRUE(m100.low1PercentFps.hasValue());
    EXPECT_DOUBLE_EQ(*m100.low1PercentFps.value, 1000.0 / 99.0);

    std::vector<double> d99(d100.begin(), d100.begin() + 99);
    const FrameMetrics m99 = metricsOf(makeSeries(d99));
    EXPECT_FALSE(m99.low1PercentFps.value.has_value());
    EXPECT_EQ(m99.quality, "low_sample");

    // n = 1: every percentile is the only value.
    const FrameMetrics m1 = metricsOf(makeSeries({16.0}));
    EXPECT_DOUBLE_EQ(*m1.p50Ms.value, 16.0);
    EXPECT_DOUBLE_EQ(*m1.p999Ms.value, 16.0);
}

TEST(FrameMetricsTest, RandomisedAgreementWithNaiveRecomputation) {
    std::mt19937 rng(424242);
    std::uniform_real_distribution<double> dist(0.5, 120.0);
    for (int n : {1, 2, 3, 17, 100, 101, 250, 999, 1000, 1500}) {
        std::vector<double> d;
        for (int i = 0; i < n; ++i) d.push_back(std::round(dist(rng) * 100.0) / 100.0);   // two decimals => many ties
        expectMatchesNaive(metricsOf(makeSeries(d)), d);
    }
}

TEST(FrameMetricsTest, InvalidDurationsAreExcludedAndCounted) {
    // zero, NaN, +inf, -inf and negative values are not frame times.
    const std::vector<double> raw = {10, 0.0, 20, kNan, 20, kInf, -kInf, 50, -5.0, 15};
    const FrameMetrics m = metricsOf(makeSeries(raw));
    EXPECT_EQ(m.framesSelected, 10);
    EXPECT_EQ(m.eligibleCount, 5);
    EXPECT_EQ(m.excluded.at("invalid_duration"), 5);
    EXPECT_EQ(m.excludedTotal, 5);
    expectMatchesNaive(m, {10, 20, 20, 50, 15});
    EXPECT_TRUE(std::isfinite(*m.avgFps.value));
    EXPECT_TRUE(std::isfinite(*m.maxMs.value));
}

TEST(FrameMetricsTest, NoEligibleIntervalMeansEveryValueIsNullNeverZero) {
    for (const auto& raw : {std::vector<double>{}, std::vector<double>{0.0, kNan, -1.0, kInf}}) {
        const FrameMetrics m = metricsOf(makeSeries(raw));
        EXPECT_EQ(m.eligibleCount, 0);
        EXPECT_EQ(m.quality, "none");
        for (const Measured<double>* v : {&m.avgFps, &m.p50Ms, &m.p95Ms, &m.p99Ms, &m.p999Ms, &m.low1PercentFps, &m.low01PercentFps,
                                          &m.minMs, &m.maxMs, &m.activeSeconds, &m.coverage}) {
            EXPECT_FALSE(v->value.has_value());
            EXPECT_EQ(v->status, MetricStatus::NotCollected);
            EXPECT_FALSE(v->reason.empty());
        }
        const nlohmann::json j = m;
        EXPECT_TRUE(j.at("avg_fps").at("value").is_null());
    }
}

TEST(FrameMetricsTest, EqualDurationsWithDistinctSequencesAreAllKept) {
    const FrameMetrics m = metricsOf(makeSeries({20, 20, 20, 20}));
    EXPECT_EQ(m.eligibleCount, 4);
    EXPECT_EQ(m.duplicatesRemoved, 0);
    EXPECT_DOUBLE_EQ(*m.avgFps.value, 50.0);
}

TEST(FrameMetricsTest, ProviderDuplicatesAreRemovedByIdentityOnce) {
    auto rows = makeRows({10, 20, 20, 50});
    rows.push_back(rows[1]);   // the same present (same seq) delivered twice
    rows.push_back(rows[3]);
    const FrameSeries s = FrameSeries::build(FrameDomain::AppFrame, rows);
    EXPECT_EQ(s.duplicatesRemoved(), 2);
    EXPECT_EQ(s.frames().size(), 4u);
    const FrameMetrics m = metricsOf(s);
    EXPECT_EQ(m.eligibleCount, 4);
    EXPECT_EQ(m.duplicatesRemoved, 2);
    EXPECT_DOUBLE_EQ(*m.avgFps.value, 40.0);
}

TEST(FrameMetricsTest, LostFramesBreakTheSeriesAndTheFrameAfterTheGapIsExcluded) {
    auto rows = makeRows({10, 10, 10, 10, 10, 10});
    for (auto& r : rows) {
        if (r.seq >= 3) r.seq += 4;   // seq 3..5 become 7..9: four rows are missing
    }
    const FrameSeries s = FrameSeries::build(FrameDomain::AppFrame, rows);
    EXPECT_EQ(s.lostFrames(), 4);
    EXPECT_EQ(s.segmentCount(), 2);
    EXPECT_TRUE(s.frames()[3].gapBefore);
    EXPECT_FALSE(s.frames()[4].gapBefore);
    const FrameMetrics m = metricsOf(s);
    EXPECT_EQ(m.lostFrames, 4);
    EXPECT_EQ(m.eligibleCount, 5);
    EXPECT_EQ(m.excluded.at("crosses_gap"), 1);
    EXPECT_NE(std::find(m.qualityNotes.begin(), m.qualityNotes.end(), "lost_frames"), m.qualityNotes.end());
}

TEST(FrameMetricsTest, ExplicitGapFlagStartsASegmentAndNeverJoins) {
    auto rows = makeRows({10, 10, 10, 10});
    rows[2].flags |= kFrameFlagGapBefore;   // a process restart before the third frame
    const FrameSeries s = FrameSeries::build(FrameDomain::AppFrame, rows);
    EXPECT_EQ(s.segmentCount(), 2);
    EXPECT_EQ(s.frames()[2].segment, 1);
    const FrameMetrics m = metricsOf(s);
    EXPECT_EQ(m.eligibleCount, 3);
    EXPECT_EQ(m.excluded.at("crosses_gap"), 1);
    // The gap flag on the very first frame has nothing before it and starts no segment.
    auto first = makeRows({10, 10});
    first[0].flags |= kFrameFlagGapBefore;
    EXPECT_EQ(FrameSeries::build(FrameDomain::AppFrame, first).segmentCount(), 1);
}

TEST(FrameMetricsTest, IncompleteFirstIntervalIsExcluded) {
    auto rows = makeRows({400, 10, 10, 10});
    rows[0].flags |= kFrameFlagIncomplete;
    const FrameMetrics m = metricsOf(FrameSeries::build(FrameDomain::AppFrame, rows));
    EXPECT_EQ(m.eligibleCount, 3);
    EXPECT_EQ(m.excluded.at("incomplete_interval"), 1);
    EXPECT_DOUBLE_EQ(*m.maxMs.value, 10.0);
}

TEST(FrameMetricsTest, OutOfOrderRowsAreProcessedInSequenceOrder) {
    const auto ordered = makeRows({10, 20, 30, 40, 50, 60});
    auto shuffled = ordered;
    std::mt19937 rng(11);
    std::shuffle(shuffled.begin(), shuffled.end(), rng);
    const FrameSeries a = FrameSeries::build(FrameDomain::AppFrame, ordered);
    const FrameSeries b = FrameSeries::build(FrameDomain::AppFrame, shuffled);
    EXPECT_GT(b.reorderedRows(), 0);
    EXPECT_EQ(a.segmentCount(), 1);
    EXPECT_EQ(b.segmentCount(), 1);
    EXPECT_EQ(nlohmann::json(metricsOf(a)).dump(), nlohmann::json(metricsOf(b)).dump());
}

TEST(FrameMetricsTest, TimestampRegressionStartsANewSegmentAndIsNeverJoined) {
    auto rows = makeRows({10, 10, 10, 10, 10, 10});
    rows[3].elapsedNs = rows[1].elapsedNs - 5 * kMs;   // the clock went backwards
    rows[4].elapsedNs = rows[3].elapsedNs + 10 * kMs;
    rows[5].elapsedNs = rows[4].elapsedNs + 10 * kMs;
    const FrameSeries s = FrameSeries::build(FrameDomain::AppFrame, rows);
    EXPECT_EQ(s.timestampRegressions(), 1);
    EXPECT_EQ(s.segmentCount(), 2);
    EXPECT_TRUE(s.frames()[3].gapBefore);
    const FrameMetrics m = metricsOf(s);
    EXPECT_EQ(m.eligibleCount, 5);
    EXPECT_EQ(m.excluded.at("crosses_gap"), 1);
}

TEST(FrameMetricsTest, GenuineLongSpikesAreNeverFilteredOut) {
    std::vector<double> d(500, 16.0);
    d[100] = 450.0;
    d[300] = 2200.0;   // a real two-second stall
    const FrameMetrics m = metricsOf(makeSeries(d));
    EXPECT_EQ(m.eligibleCount, 500);
    EXPECT_DOUBLE_EQ(*m.maxMs.value, 2200.0);
    expectMatchesNaive(m, d);
    EXPECT_EQ(m.histogram.overflowCount, 2);
    EXPECT_DOUBLE_EQ(m.histogram.overflowDurationMs, 450.0 + 2200.0);
}

TEST(FrameMetricsTest, HistogramBinsAreQuarterMillisecondsWithOverflow) {
    const std::vector<double> d = {0.1, 0.24, 0.25, 0.26, 0.5, 16.67, 99.75, 99.99, 100.0, 250.0};
    const FrameMetrics m = metricsOf(makeSeries(d));
    ASSERT_EQ(m.histogram.counts.size(), 400u);
    EXPECT_DOUBLE_EQ(m.histogram.binWidthMs, 0.25);
    EXPECT_DOUBLE_EQ(m.histogram.rangeMaxMs, 100.0);
    EXPECT_EQ(m.histogram.counts[0], 2);     // 0.1, 0.24
    EXPECT_EQ(m.histogram.counts[1], 2);     // 0.25, 0.26
    EXPECT_EQ(m.histogram.counts[2], 1);     // 0.5
    EXPECT_EQ(m.histogram.counts[66], 1);    // 16.67 / 0.25 = 66.68
    EXPECT_EQ(m.histogram.counts[399], 2);   // 99.75, 99.99
    EXPECT_EQ(m.histogram.overflowCount, 2); // 100.0 and 250.0
    std::int64_t total = m.histogram.overflowCount;
    for (auto c : m.histogram.counts) total += c;
    EXPECT_EQ(total, m.eligibleCount);
    // Independent histogram check.
    std::vector<std::int64_t> naive(400, 0);
    for (double x : d) {
        for (int b = 0; b < 400; ++b) {
            if (x >= b * 0.25 && x < (b + 1) * 0.25) { ++naive[b]; break; }
        }
    }
    EXPECT_EQ(naive, m.histogram.counts);
}

TEST(FrameMetricsTest, TargetBudgetSharesMatchNaive) {
    std::vector<double> d;
    for (int i = 0; i < 200; ++i) d.push_back(i % 10 == 0 ? 33.0 : 16.0);   // 20 frames over a 60 fps budget
    MetricsOptions o;
    o.targetFps = 60.0;
    const FrameMetrics m = metricsOf(makeSeries(d), o);
    ASSERT_TRUE(m.target.has_value());
    EXPECT_DOUBLE_EQ(m.target->budgetMs, 1000.0 / 60.0);
    EXPECT_EQ(m.target->framesOver, 20);
    EXPECT_DOUBLE_EQ(m.target->durationOverMs, 20 * 33.0);
    double sum = 0;
    for (double x : d) sum += x;
    EXPECT_DOUBLE_EQ(*m.target->frameShare.value, 20.0 / 200.0);
    EXPECT_NEAR(*m.target->timeShare.value, 660.0 / sum, 1e-12);
    // A 60 fps target is a goal: the metrics themselves do not change.
    expectMatchesNaive(m, d);

    EXPECT_FALSE(metricsOf(makeSeries(d)).target.has_value());
}

TEST(FrameMetricsTest, TargetBudgetComparisonIsStrict) {
    MetricsOptions o;
    o.targetFps = 100.0;   // budget exactly 10 ms
    const FrameMetrics m = metricsOf(makeSeries({10, 10, 10.0001, 9.9999}), o);
    EXPECT_EQ(m.target->framesOver, 1);
}

TEST(FrameMetricsTest, InvalidTargetIsRejected) {
    for (double bad : {0.0, -30.0, kNan, kInf}) {
        MetricsOptions o;
        o.targetFps = bad;
        EXPECT_FALSE(computeFrameMetrics(makeSeries({10, 20}), o).ok());
    }
}

TEST(FrameMetricsTest, CoverageReflectsMissingTimeAndIsClampedWhenInconsistent) {
    // 50 ms of frames, a 100 ms hole, then 50 ms more: the window is 200 ms and eligible time 100 ms.
    auto rows = makeRows({10, 10, 10, 10, 10, 10, 10, 10, 10, 10});
    for (std::size_t i = 5; i < rows.size(); ++i) rows[i].elapsedNs += 100 * kMs;
    const FrameMetrics m = metricsOf(FrameSeries::build(FrameDomain::AppFrame, rows));
    EXPECT_NEAR(m.rawCoverage, 0.5, 1e-9);
    EXPECT_LT(*m.coverage.value, 0.6);
    EXPECT_FALSE(m.coverageInconsistent);

    // Intervals that overlap in time sum to more than the window: clamped to 1 and flagged.
    auto overlap = makeRows({10, 10, 10, 10});
    for (auto& r : overlap) r.durationMs = 40.0;
    const FrameMetrics o = metricsOf(FrameSeries::build(FrameDomain::AppFrame, overlap));
    EXPECT_TRUE(o.coverageInconsistent);
    EXPECT_DOUBLE_EQ(*o.coverage.value, 1.0);
    EXPECT_GT(o.rawCoverage, 1.0);
    EXPECT_NE(std::find(o.qualityNotes.begin(), o.qualityNotes.end(), "coverage_inconsistent"), o.qualityNotes.end());
}

TEST(FrameMetricsTest, ExplicitWindowSelectsWholeIntervalsOnly) {
    const FrameSeries s = makeSeries({10, 10, 10, 10, 10, 10, 10, 10, 10, 10});   // timestamps 10..100 ms
    MetricsOptions o;
    o.window = SelectionWindow{20 * kMs, 70 * kMs};   // frames ending at 30,40,50,60,70 lie fully inside
    const FrameMetrics m = metricsOf(s, o);
    EXPECT_EQ(m.framesSelected, 5);
    EXPECT_EQ(m.eligibleCount, 5);
    EXPECT_DOUBLE_EQ(m.selectedDurationMs, 50.0);
    EXPECT_DOUBLE_EQ(*m.coverage.value, 1.0);
    o.window = SelectionWindow{70 * kMs, 70 * kMs};
    EXPECT_FALSE(computeFrameMetrics(s, o).ok());
}

TEST(FrameMetricsTest, OpenEndedWindowEndsAtTheLastRecordedFrame) {
    const FrameSeries s = makeSeries({10, 10, 10, 10, 10, 10, 10, 10, 10, 10});   // timestamps 10..100 ms
    MetricsOptions o;
    o.window = SelectionWindow{50 * kMs, kOpenEndNs};
    const auto m = computeFrameMetrics(s, o);
    ASSERT_TRUE(m.ok()) << m.error().technicalDetail;
    EXPECT_EQ(m.value().windowEndNs, 100 * kMs);
    EXPECT_EQ(m.value().eligibleCount, 5);
    ASSERT_TRUE(m.value().coverage.hasValue());
    EXPECT_DOUBLE_EQ(*m.value().coverage.value, 1.0);

    o.window = SelectionWindow{500 * kMs, kOpenEndNs};   // the warmup is longer than the recording
    const auto empty = computeFrameMetrics(s, o);
    ASSERT_TRUE(empty.ok()) << empty.error().technicalDetail;
    EXPECT_EQ(empty.value().eligibleCount, 0);
    EXPECT_FALSE(empty.value().coverage.hasValue());
    EXPECT_FALSE(empty.value().avgFps.hasValue());
}

TEST(FrameMetricsTest, DomainRulesKeepFrameTypesAndDisplayOutcomesApart) {
    auto rows = makeRows({10, 10, 10, 10, 10, 10});
    rows[1].frameType = FrameType::Generated;
    rows[2].displayResult = DisplayOutcome::Dropped;
    rows[3].frameType = FrameType::Unknown;

    const FrameMetrics app = metricsOf(FrameSeries::build(FrameDomain::AppFrame, rows));
    EXPECT_EQ(app.excluded.at("frame_type_mismatch"), 1);   // the generated frame
    EXPECT_EQ(app.droppedPresents, 1);                      // reported, and the presented frame still counts
    EXPECT_EQ(app.eligibleCount, 5);

    const FrameMetrics present = metricsOf(FrameSeries::build(FrameDomain::AppPresent, rows));
    EXPECT_EQ(present.eligibleCount, 5);
    EXPECT_EQ(present.droppedPresents, 1);

    const FrameMetrics shown = metricsOf(FrameSeries::build(FrameDomain::Displayed, rows));
    EXPECT_EQ(shown.excluded.at("not_displayed"), 1);
    EXPECT_EQ(shown.excluded.at("frame_type_mismatch"), 1);
    EXPECT_EQ(shown.droppedPresents, 1);
    EXPECT_EQ(shown.eligibleCount, 4);

    const FrameMetrics gen = metricsOf(FrameSeries::build(FrameDomain::Generated, rows));
    EXPECT_EQ(gen.eligibleCount, 2);                        // only the generated and the unknown-typed frame
    EXPECT_EQ(gen.excluded.at("frame_type_mismatch"), 4);
    EXPECT_EQ(gen.domain, FrameDomain::Generated);
}

TEST(FrameMetricsTest, ResultsAreDeterministic) {
    std::mt19937 rng(5);
    std::uniform_real_distribution<double> dist(1.0, 40.0);
    std::vector<double> d;
    for (int i = 0; i < 1200; ++i) d.push_back(dist(rng));
    const std::string a = nlohmann::json(metricsOf(makeSeries(d))).dump();
    const std::string b = nlohmann::json(metricsOf(makeSeries(d))).dump();
    EXPECT_EQ(a, b);
}

}  // namespace
}  // namespace ludoris::analysis
