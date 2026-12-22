#include "../../src/capture/session_clock.h"

#include <gtest/gtest.h>

namespace ludoris::capture {
namespace {

TEST(SessionClockTest, ElapsedIsRelativeToTheOrigin) {
    ClockMetadata m;
    m.qpcFrequency = 10'000'000;
    m.originQpcTicks = 5'000'000;
    const auto clock = SessionClock::fromMetadata(m);
    EXPECT_EQ(clock.toElapsed(5'000'000).value().value, 0);
    EXPECT_EQ(clock.toElapsed(15'000'000).value().value, 1'000'000'000);
    EXPECT_EQ(clock.toElapsed(4'000'000).value().value, -100'000'000);   // before the origin
}

TEST(SessionClockTest, RealClockAdvances) {
    const auto clock = SessionClock::start();
    EXPECT_GT(clock.metadata().qpcFrequency, 0);
    const auto a = clock.nowElapsed();
    const auto b = clock.nowElapsed();
    ASSERT_TRUE(a.ok() && b.ok());
    EXPECT_GE(b.value().value, a.value().value);
    EXPECT_GT(clock.metadata().originUtcMicros, 1'700'000'000'000'000LL);
}

TEST(QpcMonitorTest, DetectsRegressionsAndCountsSegments) {
    QpcMonitor m(0);
    EXPECT_FALSE(m.observe(100));
    EXPECT_FALSE(m.observe(100));   // equal is fine
    EXPECT_FALSE(m.observe(200));
    EXPECT_TRUE(m.observe(150));
    EXPECT_FALSE(m.observe(160));
    EXPECT_EQ(m.segments(), 2);
    QpcMonitor tolerant(10);
    tolerant.observe(100);
    EXPECT_FALSE(tolerant.observe(95));   // within tolerance
    EXPECT_TRUE(tolerant.observe(50));
}

}  // namespace
}  // namespace ludoris::capture
