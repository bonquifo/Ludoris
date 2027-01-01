// The performance model over SYNTHETIC windows and frames; nothing here is a measurement.
#include "analysis/model/performance_model.h"

#include <gtest/gtest.h>

namespace ludoris::analysis {
namespace {

WindowFeatures window(double ms, double gpuMs, double cpuMs, double util) {
    WindowFeatures w;
    w.evaluable = true;
    w.medianMs = ms;
    w.renderedMedianMs = ms;
    w.seconds = 5.0;
    w.gpuBusyMs = gpuMs;
    w.cpuBusyMs = cpuMs;
    w.gpuBusyRatio = gpuMs / ms;
    w.cpuBusyRatio = cpuMs / ms;
    w.gpuUtilPercent = util;
    return w;
}

TEST(PerformanceModel, EachStretchIsClassedByTheRulesThresholds) {
    const std::vector<WindowFeatures> windows{window(10, 9.5, 4, 98), window(10, 4, 9.5, 40), window(10, 7.5, 7.5, 70)};
    const auto m = buildModel(windows, {}, 0, std::nullopt, RulesConfig{});
    ASSERT_EQ(m.stretches.size(), 3u);
    EXPECT_EQ(m.stretches[0].limit, Limit::Gpu);
    EXPECT_EQ(m.stretches[1].limit, Limit::Cpu);
    EXPECT_EQ(m.stretches[2].limit, Limit::None);
}

TEST(PerformanceModel, AWindowThatCouldNotBeEvaluatedIsLeftOut) {
    auto w = window(10, 9.5, 4, 98);
    w.evaluable = false;
    EXPECT_TRUE(buildModel({w}, {}, 0, std::nullopt, RulesConfig{}).stretches.empty());
}

TEST(PerformanceModel, ACappedStretchCarriesTheRateItHolds) {
    auto w = window(16.67, 5, 4, 30);
    w.pacingShare = 0.99;
    w.pacingRateFps = 60.0;
    const auto m = buildModel({w}, {}, 0, std::nullopt, RulesConfig{});
    EXPECT_EQ(m.stretches[0].limit, Limit::Cap);
    EXPECT_DOUBLE_EQ(*m.stretches[0].capRate, 60.0);
}

TEST(PerformanceModel, TheSlowestFramesAreSplitByWhatWasBusy) {
    std::vector<Present> frames;
    for (int i = 0; i < 990; ++i) frames.push_back({5.0, 2.0, 2.0});
    for (int i = 0; i < 6; ++i) frames.push_back({40.0, 2.0, 38.0});   // graphics busy
    for (int i = 0; i < 4; ++i) frames.push_back({30.0, 29.0, 2.0});   // processor busy
    const auto m = buildModel({}, frames, 1000, std::nullopt, RulesConfig{});
    EXPECT_EQ(m.frames, 1000);
    EXPECT_EQ(m.slowFrames, 10);
    EXPECT_EQ(m.slowGpu, 6);
    EXPECT_EQ(m.slowCpu, 4);
}

TEST(PerformanceModel, OrdinaryFramesInTheSlowestShareDoNotHideAFewStalls) {
    std::vector<Present> frames;
    for (int i = 0; i < 997; ++i) frames.push_back({5.0, 0.1, 4.9});   // an even, graphics-busy run
    for (int i = 0; i < 3; ++i) frames.push_back({85.0, 82.0, 4.9});   // processor stalls
    const auto m = buildModel({}, frames, 1000, std::nullopt, RulesConfig{});
    EXPECT_EQ(m.slowFrames, 3);
    EXPECT_EQ(m.slowCpu, 3);
    EXPECT_EQ(m.slowGpu, 0);
}

TEST(PerformanceModel, SurvivesStorageAsJsonAndRefusesOtherVersions) {
    auto w = window(10, 9.5, 4, 98);
    w.busiestThreadCores = 0.5;
    const std::vector<Present> frames{{10.0, 4.0, 9.5}, {150.0, 4.0, 9.5}};
    const auto m = buildModel({w}, frames, 2, std::nullopt, RulesConfig{});
    const auto back = modelFromJson(nlohmann::json::parse(toJson(m).dump()));
    ASSERT_TRUE(back);
    EXPECT_EQ(back->stretches.size(), 1u);
    EXPECT_DOUBLE_EQ(*back->stretches[0].threadCores, 0.5);
    EXPECT_FALSE(back->stretches[0].shownFps);
    EXPECT_EQ(back->overflowCount, 1);
    EXPECT_EQ(back->frames, 2);
    auto other = toJson(m);
    other["version"] = "model/0.9.0";
    EXPECT_FALSE(modelFromJson(other));
    EXPECT_FALSE(modelFromJson(nlohmann::json::parse("{}")));
}

}  // namespace
}  // namespace ludoris::analysis
