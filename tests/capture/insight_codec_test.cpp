// The per-frame values and presentation settings added for GAME_INSIGHT_PLAN, through the spool and the live readout.
// Synthetic frames only.
#include "../../src/capture/live_rate.h"
#include "../../src/capture/spool_format.h"

#include <gtest/gtest.h>

namespace {

using namespace ludoris;
using namespace ludoris::capture;

FrameSample frame(double atSeconds, double ms, FrameDomain domain) {
    FrameSample f;
    f.process.pid = 42;
    f.swapchainKey = "0x1";
    f.elapsed = ElapsedNs{static_cast<std::int64_t>(atSeconds * 1e9)};
    f.duration = Milliseconds{ms};
    f.domain = domain;
    return f;
}

TEST(SpoolCodec, ExtraTimingsAndPresentationRoundTrip) {
    auto f = frame(1.0, 16.0, FrameDomain::AppFrame);
    f.inPresentApiMs = 0.25;
    f.untilDisplayedMs = 12.0;
    f.gpuTimeMs = 0.0;
    f.presentation = PresentInfo{PresentModeKind::ComposedFlip, 1, false, 0x200u};
    const auto d = spool::decodeFrame(spool::encodeFrame(3, f));
    ASSERT_TRUE(d);
    EXPECT_NEAR(*d.value().inPresentApiMs, 0.25, 1e-6);
    EXPECT_NEAR(*d.value().untilDisplayedMs, 12.0, 1e-6);
    ASSERT_TRUE(d.value().gpuTimeMs);
    EXPECT_EQ(*d.value().gpuTimeMs, 0.0);
    EXPECT_FALSE(d.value().gpuLatencyMs);
    EXPECT_FALSE(d.value().animationErrorMs);
    ASSERT_TRUE(d.value().presentation);
    EXPECT_EQ(*d.value().presentation, *f.presentation);
}

TEST(SpoolCodec, PcLatencyAndHybridPresentRoundTripWithAndWithoutTheOtherExtras) {
    auto alone = frame(1.0, 16.0, FrameDomain::AppFrame);
    alone.pcLatencyMs = 31.5;
    alone.hybridPresent = false;
    const auto a = spool::decodeFrame(spool::encodeFrame(1, alone));
    ASSERT_TRUE(a);
    ASSERT_TRUE(a.value().pcLatencyMs);
    EXPECT_NEAR(*a.value().pcLatencyMs, 31.5, 1e-6);
    EXPECT_EQ(a.value().hybridPresent, std::optional<bool>(false));
    EXPECT_FALSE(a.value().gpuTimeMs);

    auto all = alone;
    all.gpuTimeMs = 4.0;
    all.hybridPresent = true;
    all.presentation = PresentInfo{PresentModeKind::ComposedFlip, 1, false, 0x200u};
    const auto b = spool::decodeFrame(spool::encodeFrame(2, all));
    ASSERT_TRUE(b);
    EXPECT_NEAR(*b.value().gpuTimeMs, 4.0, 1e-6);
    EXPECT_NEAR(*b.value().pcLatencyMs, 31.5, 1e-6);
    EXPECT_EQ(b.value().hybridPresent, std::optional<bool>(true));
    EXPECT_EQ(*b.value().presentation, *all.presentation);
}

TEST(SpoolCodec, FrameWithoutExtrasHasNone) {
    const auto d = spool::decodeFrame(spool::encodeFrame(1, frame(1.0, 16.0, FrameDomain::AppFrame)));
    ASSERT_TRUE(d);
    EXPECT_FALSE(d.value().inPresentApiMs);
    EXPECT_FALSE(d.value().presentation);
}

TEST(LiveRate, ShownFramesAreCountedApartFromDrawnOnes) {
    LiveRate rate;
    const auto now = LiveRate::Time{} + std::chrono::seconds(100);
    for (int i = 1; i <= 200; ++i) rate.add(frame(i * 0.005, 5.0, FrameDomain::AppFrame), now);
    for (int i = 1; i <= 60; ++i) rate.add(frame(i / 60.0, 1000.0 / 60.0, FrameDomain::Displayed), now);
    const auto reading = rate.read(now);
    ASSERT_TRUE(reading);
    EXPECT_NEAR(reading->fps, 200.0, 2.0);
    ASSERT_TRUE(reading->shownFps);
    EXPECT_NEAR(*reading->shownFps, 60.0, 1.0);
}

}  // namespace
