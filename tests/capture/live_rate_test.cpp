// The live readout's arithmetic, on synthetic frames.
#include "../../src/capture/live_rate.h"

#include <gtest/gtest.h>

namespace {

using namespace ludoris;
using namespace ludoris::capture;
using std::chrono::milliseconds;
using std::chrono::seconds;

FrameSample frame(double atSeconds, double ms, FrameDomain domain = FrameDomain::AppFrame) {
    FrameSample f;
    f.elapsed = ElapsedNs{static_cast<std::int64_t>(atSeconds * 1e9)};
    f.duration = Milliseconds{ms};
    f.domain = domain;
    return f;
}

TEST(LiveRate, ReadsNothingBeforeTheFirstFrame) {
    LiveRate rate;
    EXPECT_FALSE(rate.read(LiveRate::Time{}));
}

TEST(LiveRate, CoversOnlyTheNewestSecondOfFrameTime) {
    LiveRate rate;
    const auto now = LiveRate::Time{} + seconds(100);
    for (int i = 0; i < 100; ++i) rate.add(frame(i * 0.02, 20), now);          // 2 s at 50 FPS ...
    for (int i = 1; i <= 100; ++i) rate.add(frame(2.0 + i * 0.01, 10), now);   // ... then 1 s at 100, in one burst
    const auto reading = rate.read(now);
    ASSERT_TRUE(reading);
    EXPECT_NEAR(reading->fps, 100.0, 1.0);
    EXPECT_NEAR(reading->frameMs, 10.0, 0.1);
}

TEST(LiveRate, GoesBlankWhenFramesStopArriving) {
    LiveRate rate;
    const auto start = LiveRate::Time{} + seconds(100);
    rate.add(frame(1.0, 10), start);
    EXPECT_TRUE(rate.read(start + seconds(2)));
    EXPECT_FALSE(rate.read(start + milliseconds(3500)));
}

TEST(LiveRate, NeverMixesTheTwoSeries) {
    LiveRate rate;
    const auto now = LiveRate::Time{} + seconds(100);
    rate.add(frame(1.00, 50, FrameDomain::AppPresent), now);
    EXPECT_NEAR(rate.read(now)->fps, 20.0, 0.1) << "app_present stands in until app_frame is seen";
    rate.add(frame(1.01, 10, FrameDomain::AppFrame), now);
    rate.add(frame(1.02, 50, FrameDomain::AppPresent), now);
    rate.add(frame(1.02, 40, FrameDomain::Displayed), now);
    EXPECT_NEAR(rate.read(now)->fps, 100.0, 0.1);
    rate.reset();
    EXPECT_FALSE(rate.read(now));
}

}  // namespace
