#include "metrics_test_support.h"

#include <gtest/gtest.h>

#include <limits>
#include <random>

namespace ludoris::analysis {
namespace {

using namespace ludoris::analysis::testing;

constexpr double kNan = std::numeric_limits<double>::quiet_NaN();

DownsampleRequest req(std::int64_t startNs, std::int64_t endNs, std::size_t buckets) {
    DownsampleRequest r;
    r.startNs = startNs;
    r.endNs = endNs;
    r.maxBuckets = buckets;
    return r;
}

TEST(DownsampleTest, KeepsTheTrueMinimumAndMaximumOfEveryBucket) {
    // 10 000 frames of 5 ms with one 500 ms spike and one 0.5 ms dip: nothing may be smoothed away.
    std::vector<double> d(10000, 5.0);
    d[4321] = 500.0;
    d[7777] = 0.5;
    const FrameSeries s = makeSeries(d);
    const std::int64_t end = s.frames().back().elapsedNs;
    auto r = downsampleFrameTimes(s, req(0, end, 100));
    ASSERT_TRUE(r.ok());
    const Downsampled& out = r.value();
    EXPECT_LE(out.buckets.size(), 100u);
    double gmax = 0, gmin = 1e9;
    std::int64_t total = 0;
    double weighted = 0;
    for (const Bucket& b : out.buckets) {
        ASSERT_FALSE(b.empty);
        gmax = std::max(gmax, *b.max);
        gmin = std::min(gmin, *b.min);
        total += b.count;
        weighted += *b.mean * static_cast<double>(b.count);
        EXPECT_LE(*b.min, *b.mean);
        EXPECT_LE(*b.mean, *b.max);
    }
    EXPECT_DOUBLE_EQ(gmax, 500.0);
    EXPECT_DOUBLE_EQ(gmin, 0.5);
    EXPECT_EQ(total, 10000);
    EXPECT_EQ(out.totalCount, 10000);
    double sum = 0;
    for (double x : d) sum += x;
    EXPECT_NEAR(weighted, sum, sum * 1e-12);
    EXPECT_EQ(out.algorithm, "downsample/1.0.0");
}

TEST(DownsampleTest, AgreesWithAnIndependentPerBucketScan) {
    std::mt19937 rng(99);
    std::uniform_real_distribution<double> dist(1.0, 50.0);
    std::vector<TimedValue> samples;
    for (int i = 0; i < 3000; ++i) samples.push_back({static_cast<std::int64_t>(i) * 1'000'003, dist(rng), false});
    const std::int64_t start = 100 * kMs, end = 2500 * kMs;
    auto r = downsample(samples, req(start, end, 37));
    ASSERT_TRUE(r.ok());
    std::int64_t placed = 0;
    for (std::size_t bi = 0; bi < r.value().buckets.size(); ++bi) {
        const Bucket& b = r.value().buckets[bi];
        const bool last = bi + 1 == r.value().buckets.size();
        std::int64_t count = 0;
        double mn = 1e18, mx = -1e18, sum = 0;
        for (const TimedValue& s : samples) {
            if (s.tNs >= b.startNs && (s.tNs < b.endNs || (last && s.tNs == b.endNs))) {
                ++count;
                mn = std::min(mn, s.value);
                mx = std::max(mx, s.value);
                sum += s.value;
            }
        }
        EXPECT_EQ(b.count, count) << "bucket " << bi;
        if (count > 0) {
            EXPECT_DOUBLE_EQ(*b.min, mn);
            EXPECT_DOUBLE_EQ(*b.max, mx);
            EXPECT_NEAR(*b.mean, sum / static_cast<double>(count), 1e-9);
        }
        placed += count;
    }
    EXPECT_EQ(placed, r.value().totalCount);
    EXPECT_EQ(r.value().totalCount + r.value().outsideWindow, 3000);
    EXPECT_EQ(r.value().buckets.front().startNs, start);
    EXPECT_EQ(r.value().buckets.back().endNs, end);
}

TEST(DownsampleTest, EmptyBucketsAreGapsWithNullStatisticsNeverZero) {
    std::vector<TimedValue> samples = {{5 * kMs, 10.0, false}, {6 * kMs, 12.0, false}, {95 * kMs, 40.0, false}};
    auto r = downsample(samples, req(0, 100 * kMs, 10));
    ASSERT_TRUE(r.ok());
    ASSERT_EQ(r.value().buckets.size(), 10u);
    EXPECT_EQ(r.value().buckets[0].count, 2);
    EXPECT_DOUBLE_EQ(*r.value().buckets[0].mean, 11.0);
    for (std::size_t i = 1; i < 9; ++i) {
        const Bucket& b = r.value().buckets[i];
        EXPECT_TRUE(b.empty);
        EXPECT_EQ(b.count, 0);
        EXPECT_FALSE(b.min.has_value());
        EXPECT_FALSE(b.max.has_value());
        EXPECT_FALSE(b.mean.has_value());
    }
    const nlohmann::json j = r.value();
    EXPECT_TRUE(j.at("buckets").at(3).at("min").is_null());
    EXPECT_TRUE(j.at("buckets").at(3).at("empty").get<bool>());
}

TEST(DownsampleTest, SegmentGapsAreFlaggedOnTheBucketThatHoldsThem) {
    auto rows = makeRows(std::vector<double>(40, 10.0));
    rows[20].flags |= kFrameFlagGapBefore;
    const FrameSeries s = FrameSeries::build(FrameDomain::AppFrame, rows);
    ASSERT_EQ(s.segmentCount(), 2);
    auto r = downsampleFrameTimes(s, req(0, s.frames().back().elapsedNs, 4));
    ASSERT_TRUE(r.ok());
    int flagged = 0;
    for (const Bucket& b : r.value().buckets) flagged += b.containsGap ? 1 : 0;
    EXPECT_EQ(flagged, 1);
    const std::int64_t gapT = s.frames()[20].elapsedNs;
    for (const Bucket& b : r.value().buckets) {
        if (b.containsGap) {
            EXPECT_LE(b.startNs, gapT);
            EXPECT_GE(b.endNs, gapT);
        }
    }
}

TEST(DownsampleTest, InvalidValuesAreCountedAndNeverAveraged) {
    auto rows = makeRows({10, 0.0, 20, kNan, 30});
    const FrameSeries s = FrameSeries::build(FrameDomain::AppFrame, rows);
    auto r = downsampleFrameTimes(s, req(0, s.frames().back().elapsedNs, 1));
    ASSERT_TRUE(r.ok());
    ASSERT_EQ(r.value().buckets.size(), 1u);
    const Bucket& b = r.value().buckets[0];
    EXPECT_EQ(b.count, 3);
    EXPECT_EQ(b.invalidCount, 2);
    EXPECT_DOUBLE_EQ(*b.min, 10.0);
    EXPECT_DOUBLE_EQ(*b.max, 30.0);
    EXPECT_DOUBLE_EQ(*b.mean, 20.0);
    EXPECT_EQ(r.value().invalidCount, 2);
}

TEST(DownsampleTest, SamplesOutsideTheWindowAreCountedNotPlaced) {
    std::vector<TimedValue> samples = {{-1, 1.0, false}, {0, 2.0, false}, {50, 3.0, false}, {100, 4.0, false}, {101, 5.0, false}};
    auto r = downsample(samples, req(0, 100, 5));
    ASSERT_TRUE(r.ok());
    EXPECT_EQ(r.value().outsideWindow, 2);
    EXPECT_EQ(r.value().totalCount, 3);
    EXPECT_EQ(r.value().buckets.back().count, 1);   // t == end belongs to the last bucket
    EXPECT_DOUBLE_EQ(*r.value().buckets.back().max, 4.0);
}

TEST(DownsampleTest, FewSamplesPerBucketReproduceTheRawValues) {
    std::vector<TimedValue> samples;
    for (int i = 0; i < 10; ++i) samples.push_back({i * 10, 1.0 + i, false});
    auto r = downsample(samples, req(0, 99, 10));
    ASSERT_TRUE(r.ok());
    ASSERT_EQ(r.value().buckets.size(), 10u);
    for (int i = 0; i < 10; ++i) {
        const Bucket& b = r.value().buckets[static_cast<std::size_t>(i)];
        EXPECT_EQ(b.count, 1);
        EXPECT_DOUBLE_EQ(*b.min, 1.0 + i);
        EXPECT_DOUBLE_EQ(*b.max, 1.0 + i);
        EXPECT_DOUBLE_EQ(*b.mean, 1.0 + i);
    }
}

TEST(DownsampleTest, RejectsBadRequests) {
    const std::vector<TimedValue> none;
    EXPECT_FALSE(downsample(none, req(10, 10, 5)).ok());
    EXPECT_FALSE(downsample(none, req(10, 5, 5)).ok());
    EXPECT_FALSE(downsample(none, req(0, 10, 0)).ok());
    EXPECT_FALSE(downsample(none, req(0, 10, kMaxDownsampleBuckets + 1)).ok());
    // A one-bucket window over no samples is a single empty gap.
    auto r = downsample(none, req(0, 10, 1));
    ASSERT_TRUE(r.ok());
    ASSERT_EQ(r.value().buckets.size(), 1u);
    EXPECT_TRUE(r.value().buckets[0].empty);
}

TEST(DownsampleTest, IsDeterministicAndIndependentOfSampleOrder) {
    std::mt19937 rng(3);
    std::uniform_real_distribution<double> dist(1.0, 90.0);
    std::vector<TimedValue> a;
    for (int i = 0; i < 500; ++i) a.push_back({static_cast<std::int64_t>(i) * 2 * kMs, dist(rng), i % 97 == 0});
    auto b = a;
    std::shuffle(b.begin(), b.end(), rng);
    const auto ra = downsample(a, req(0, 1000 * kMs, 50));
    const auto rb = downsample(b, req(0, 1000 * kMs, 50));
    ASSERT_TRUE(ra.ok() && rb.ok());
    ASSERT_EQ(ra.value().buckets.size(), rb.value().buckets.size());
    for (std::size_t i = 0; i < ra.value().buckets.size(); ++i) {
        const Bucket& x = ra.value().buckets[i];
        const Bucket& y = rb.value().buckets[i];
        EXPECT_EQ(x.count, y.count);
        EXPECT_EQ(x.min, y.min);
        EXPECT_EQ(x.max, y.max);
        EXPECT_EQ(x.containsGap, y.containsGap);
        ASSERT_EQ(x.mean.has_value(), y.mean.has_value());
        if (x.mean) EXPECT_NEAR(*x.mean, *y.mean, 1e-9);
    }
}

}  // namespace
}  // namespace ludoris::analysis
