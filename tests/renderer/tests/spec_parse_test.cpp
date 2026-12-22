#include "spec_parse.h"

#include "renderer_limits.h"

#include <gtest/gtest.h>

using namespace ludoris;
using namespace ludoris::renderer;

TEST(RendererSpecParse, HitchListParsesAndSorts) {
    Notes notes;
    auto r = parseHitchList("5:100, 1.5:30", notes);
    ASSERT_TRUE(r.ok());
    ASSERT_EQ(r.value().size(), 2u);
    EXPECT_EQ(r.value()[0], (Hitch{1.5, 30}));
    EXPECT_EQ(r.value()[1], (Hitch{5, 100}));
    EXPECT_TRUE(notes.empty());
}

TEST(RendererSpecParse, HitchLimitsAreClampedWithNotes) {
    Notes notes;
    auto r = parseHitchList("-3:0,99999:100000", notes);
    ASSERT_TRUE(r.ok());
    EXPECT_EQ(r.value()[0], (Hitch{0, 1}));
    EXPECT_EQ(r.value()[1], (Hitch{limits::kMaxEventTimeS, limits::kMaxHitchMs}));
    EXPECT_EQ(notes.size(), 4u);
}

TEST(RendererSpecParse, HitchRejectsMalformed) {
    Notes notes;
    for (const char* bad : {"", "1", "1:2:3", "a:2", "1:b", "1:nan", "1:inf", "1:2,", ",", "1:2x"}) {
        auto r = parseHitchList(bad, notes);
        ASSERT_FALSE(r.ok()) << bad;
        EXPECT_EQ(r.error().code, ErrorCode::InvalidArgument) << bad;
    }
}

TEST(RendererSpecParse, HitchCountIsCapped) {
    std::string text;
    for (std::size_t i = 0; i < limits::kMaxHitches + 10; ++i) text += (i ? "," : "") + std::to_string(i) + ":5";
    Notes notes;
    auto r = parseHitchList(text, notes);
    ASSERT_TRUE(r.ok());
    EXPECT_EQ(r.value().size(), limits::kMaxHitches);
    EXPECT_FALSE(notes.empty());
}

TEST(RendererSpecParse, BurstListParsesAndClampsTo512MiB) {
    Notes notes;
    auto r = parseBurstList("2:64,0.5:1000,3:0", notes);
    ASSERT_TRUE(r.ok());
    ASSERT_EQ(r.value().size(), 3u);
    EXPECT_EQ(r.value()[0], (IoBurst{0.5, 512}));
    EXPECT_EQ(r.value()[1], (IoBurst{2, 64}));
    EXPECT_EQ(r.value()[2], (IoBurst{3, 1}));
    EXPECT_EQ(notes.size(), 2u);
}

TEST(RendererSpecParse, BurstRejectsMalformed) {
    Notes notes;
    for (const char* bad : {"", "5", "5:", ":5", "5:x", "5:1:2"}) EXPECT_FALSE(parseBurstList(bad, notes).ok()) << bad;
}

TEST(RendererSpecParse, AllocChurn) {
    Notes notes;
    auto r = parseAllocSpec("churn:150", notes);
    ASSERT_TRUE(r.ok());
    EXPECT_EQ(r.value().kind, AllocSpec::Kind::Churn);
    EXPECT_EQ(r.value().mbPerSec, 150);
}

TEST(RendererSpecParse, AllocRetainCapIsOneGiB) {
    Notes notes;
    auto r = parseAllocSpec("retain:600:5000", notes);
    ASSERT_TRUE(r.ok());
    EXPECT_EQ(r.value().kind, AllocSpec::Kind::Retain);
    EXPECT_EQ(r.value().mbPerMin, 600);
    EXPECT_EQ(r.value().capMb, limits::kMaxRetainCapMb);
    EXPECT_EQ(notes.size(), 1u);
}

TEST(RendererSpecParse, AllocRejectsMalformed) {
    Notes notes;
    for (const char* bad : {"", "churn", "churn:", "churn:1:2", "retain:5", "retain:5:x", "grow:5", "retain:5:6:7"})
        EXPECT_FALSE(parseAllocSpec(bad, notes).ok()) << bad;
}

TEST(RendererSpecParse, StrictNumbers) {
    EXPECT_FALSE(parseDouble("", "x").ok());
    EXPECT_FALSE(parseDouble("1.5abc", "x").ok());
    EXPECT_FALSE(parseDouble("nan", "x").ok());
    EXPECT_TRUE(parseDouble(" 2.5 ", "x").ok());
    EXPECT_FALSE(parseInt("1.5", "x").ok());
    EXPECT_FALSE(parseUnsigned("-1", "x").ok());
    EXPECT_EQ(parseHex64("0x1A2b", "x").value(), 0x1A2Bu);
    EXPECT_FALSE(parseHex64("xyz", "x").ok());
}

TEST(RendererSpecParse, GpuLoadChunkKeepsEachDrawUnderTheBudget) {
    EXPECT_EQ(gpuLoadChunk(1280 * 720), static_cast<std::int64_t>(limits::kMaxPixelIterationsPerDraw / (1280.0 * 720.0)));
    EXPECT_EQ(gpuLoadChunk(1), limits::kMaxGpuLoad);
    EXPECT_GE(gpuLoadChunk(1ll << 40), 1);
}
