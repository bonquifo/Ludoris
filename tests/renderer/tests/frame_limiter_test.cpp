#include "frame_limiter.h"

#include <gtest/gtest.h>

#include <cstdint>

using namespace ludoris::renderer;

namespace {
constexpr std::int64_t kFreq = 10'000'000;  // 10 MHz QPC, like most Windows 10/11 hosts
}

TEST(RendererFrameLimiter, DisabledReturnsZero) {
    FrameLimiter l(kFreq);
    l.configure(0);
    EXPECT_FALSE(l.enabled());
    EXPECT_EQ(l.nextDeadline(12345), 0);
}

TEST(RendererFrameLimiter, FirstCallDoesNotWait) {
    FrameLimiter l(kFreq);
    l.configure(60);
    EXPECT_EQ(l.nextDeadline(5000), 5000);
}

TEST(RendererFrameLimiter, DeadlinesAreExactlyAnchoredWithoutDrift) {
    FrameLimiter l(kFreq);
    l.configure(60);
    const std::int64_t first = l.nextDeadline(1000);
    std::int64_t last = first;
    for (int i = 0; i < 6000; ++i) last = l.nextDeadline(last + 100);  // always 10 us late
    // 6000 frames at 60 fps = exactly 100 s = 1e9 ticks, to within one tick of rounding.
    EXPECT_NEAR(static_cast<double>(last - first), 1.0e9, 1.0);
    EXPECT_EQ(l.resyncCount(), 0);
}

TEST(RendererFrameLimiter, NonIntegerPeriodsDoNotAccumulateError) {
    FrameLimiter l(kFreq);
    l.configure(144);  // 69444.44 ticks
    const std::int64_t first = l.nextDeadline(0);
    std::int64_t last = first;
    for (int i = 0; i < 14400; ++i) last = l.nextDeadline(last);
    EXPECT_NEAR(static_cast<double>(last - first), 1.0e9, 1.0);
}

TEST(RendererFrameLimiter, ShortStallIsAbsorbedWithoutResync) {
    FrameLimiter l(kFreq);
    l.configure(100);  // 100000 ticks per frame
    l.nextDeadline(0);
    const std::int64_t d1 = l.nextDeadline(0);
    EXPECT_EQ(d1, 100000);
    // The next frame finishes 1.5 periods late: the following deadline is still on the original grid.
    const std::int64_t d2 = l.nextDeadline(d1 + 150000);
    EXPECT_EQ(d2, 200000);
    EXPECT_EQ(l.resyncCount(), 0);
}

TEST(RendererFrameLimiter, LongStallResyncsInsteadOfBursting) {
    FrameLimiter l(kFreq);
    l.configure(100);
    l.nextDeadline(0);
    l.nextDeadline(0);
    const std::int64_t stallEnd = 5'000'000;  // half a second late
    const std::int64_t d = l.nextDeadline(stallEnd);
    EXPECT_EQ(d, stallEnd);  // no catch-up burst: restart the grid from "now"
    EXPECT_EQ(l.resyncCount(), 1);
    EXPECT_EQ(l.nextDeadline(stallEnd), stallEnd + 100000);
}

TEST(RendererFrameLimiter, ReconfigureReanchors) {
    FrameLimiter l(kFreq);
    l.configure(60);
    l.nextDeadline(0);
    l.nextDeadline(0);
    l.configure(30);
    EXPECT_EQ(l.nextDeadline(777), 777);
    EXPECT_EQ(l.nextDeadline(777), 777 + 333333);
}
