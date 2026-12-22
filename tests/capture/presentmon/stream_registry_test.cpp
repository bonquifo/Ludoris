#include "../../../src/capture/presentmon/stream_registry.h"

#include <gtest/gtest.h>

namespace ludoris::capture::presentmon {
namespace {

constexpr std::int64_t kFreq = 10'000'000;

void present(StreamRegistry& r, std::uint32_t pid, const char* chain, int count, double startSecond, double perSecond, bool dropped = false) {
    for (int i = 0; i < count; ++i) {
        const double t = startSecond + static_cast<double>(i) / perSecond;
        r.observePresent(pid, chain, "DXGI", static_cast<std::int64_t>(t * static_cast<double>(kFreq)), dropped);
    }
}

TEST(StreamRegistryTest, EmptyRegistryHasNoRecommendation) {
    StreamRegistry r(kFreq);
    EXPECT_EQ(r.recommend().status, RecommendationStatus::NoStreams);
    EXPECT_FALSE(r.effectiveStream().has_value());
}

TEST(StreamRegistryTest, TooFewPresentsIsInsufficient) {
    StreamRegistry r(kFreq);
    present(r, 1, "0xa", 5, 1.0, 60);
    EXPECT_EQ(r.recommend().status, RecommendationStatus::Insufficient);
}

TEST(StreamRegistryTest, BusiestStreamIsRecommended) {
    StreamRegistry r(kFreq);
    present(r, 1, "0xa", 300, 1.0, 60);   // render stream
    present(r, 1, "0xb", 30, 1.0, 6);     // a minor stream
    const auto rec = r.recommend();
    EXPECT_EQ(rec.status, RecommendationStatus::Recommended);
    EXPECT_EQ(rec.streamKey.value(), "1:0xa");
    EXPECT_EQ(r.effectiveStream().value(), "1:0xa");
    const auto s = r.streams();
    ASSERT_EQ(s.size(), 2u);
    EXPECT_EQ(s[0].key, "1:0xa");
    EXPECT_EQ(s[0].totalPresents, 300u);
    EXPECT_EQ(s[1].totalPresents, 30u);   // never summed into the first
}

TEST(StreamRegistryTest, TopTwoWithinTwentyPercentAreAmbiguous) {
    StreamRegistry r(kFreq);
    present(r, 1, "0xa", 100, 1.0, 100);
    present(r, 1, "0xb", 85, 1.0, 100);   // 15% below the top
    const auto rec = r.recommend();
    EXPECT_EQ(rec.status, RecommendationStatus::Ambiguous);
    EXPECT_FALSE(rec.streamKey.has_value());
    ASSERT_EQ(rec.candidates.size(), 2u);
    EXPECT_EQ(rec.candidates[0], "1:0xa");
    EXPECT_EQ(rec.candidates[1], "1:0xb");
    EXPECT_FALSE(r.effectiveStream().has_value());   // the caller must choose
}

TEST(StreamRegistryTest, ExactlyTwentyPercentBelowIsStillAmbiguousAndBeyondIsNot) {
    StreamRegistry edge(kFreq);
    present(edge, 1, "0xa", 100, 1.0, 100);
    present(edge, 1, "0xb", 80, 1.0, 100);
    EXPECT_EQ(edge.recommend().status, RecommendationStatus::Ambiguous);
    StreamRegistry clear(kFreq);
    present(clear, 1, "0xa", 100, 1.0, 100);
    present(clear, 1, "0xb", 79, 1.0, 100);
    EXPECT_EQ(clear.recommend().status, RecommendationStatus::Recommended);
}

TEST(StreamRegistryTest, ManualSelectionResolvesAmbiguityAndMustExist) {
    StreamRegistry r(kFreq);
    present(r, 1, "0xa", 100, 1.0, 100);
    present(r, 1, "0xb", 95, 1.0, 100);
    ASSERT_EQ(r.recommend().status, RecommendationStatus::Ambiguous);
    EXPECT_EQ(r.select("1:0xzz").ok(), false);
    EXPECT_EQ(r.select("1:0xzz").error().code, ErrorCode::NotFound);
    ASSERT_TRUE(r.select("1:0xb").ok());
    EXPECT_EQ(r.selected().value(), "1:0xb");
    EXPECT_EQ(r.effectiveStream().value(), "1:0xb");
    r.clearSelection();
    EXPECT_FALSE(r.effectiveStream().has_value());
}

TEST(StreamRegistryTest, SustainedMeansTheRecentWindowNotTheWholeCapture) {
    StreamRegistry r(kFreq, StreamRegistryOptions{10, 30, 0.20});
    present(r, 1, "0xloading", 600, 0.0, 120);    // 5 s of heavy presenting early on, then silence
    present(r, 1, "0xgame", 900, 40.0, 60);       // 15 s of steady presenting much later
    const auto rec = r.recommend();
    EXPECT_EQ(rec.status, RecommendationStatus::Recommended);
    EXPECT_EQ(rec.streamKey.value(), "1:0xgame");
    EXPECT_GT(r.streams()[0].totalPresents, 0u);
}

TEST(StreamRegistryTest, JsonSummaryCarriesStreamsAndRecommendation) {
    StreamRegistry r(kFreq);
    present(r, 7, "0xa", 100, 1.0, 100);
    present(r, 7, "0xb", 90, 1.0, 100, /*dropped=*/true);
    const auto j = r.toJson();
    ASSERT_EQ(j["streams"].size(), 2u);
    EXPECT_EQ(j["recommendation"]["status"], "ambiguous");
    EXPECT_EQ(j["streams"][1]["dropped_presents"], 90);
    EXPECT_TRUE(j["selected"].is_null());
    EXPECT_EQ(j["streams"][0]["runtime"], "DXGI");
}

}  // namespace
}  // namespace ludoris::capture::presentmon
