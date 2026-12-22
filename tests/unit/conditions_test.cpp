#include "domain/conditions.h"

#include <gtest/gtest.h>

using namespace ludoris;

namespace {
template <class T>
Sourced<T> manual(T v) {
    return Sourced<T>{std::move(v), ValueSource::Manual};
}

TestConditions validConditions() {
    TestConditions c;
    c.routeId = "city-center-loop";
    c.width = manual(3840);
    c.height = manual(2160);
    c.qualityPreset = manual(std::string("High"));
    c.renderScale = manual(1.0);
    c.upscaler = manual(UpscalerMode::Native);
    c.frameGeneration = manual(OnOffUnknown::Off);
    c.rayTracing = manual(RayTracingMode::Off);
    c.capMode = CapMode::Uncapped;
    c.vsync = manual(OnOffUnknown::Off);
    c.displayRefreshHz = Sourced<double>{144.0, ValueSource::Detected};
    c.targetFps = 60.0;
    return c;
}
}  // namespace

TEST(Conditions, DefaultsAreAllUnknownAndValid) {
    const TestConditions c;
    EXPECT_TRUE(conditionsIssues(c).empty());
    EXPECT_EQ(c.capMode, CapMode::Unknown);
    EXPECT_EQ(c.width.source, ValueSource::Unknown);
    EXPECT_FALSE(c.width.value.has_value());
}

TEST(Conditions, FullyManualConditionsAreValid) { EXPECT_TRUE(validateConditions(validConditions()).ok()); }

TEST(Conditions, ValueWithUnknownSourceIsRejected) {
    auto c = validConditions();
    c.width = Sourced<int>{1920, ValueSource::Unknown};
    const auto issues = conditionsIssues(c);
    ASSERT_FALSE(issues.empty());
    EXPECT_NE(issues[0].find("width"), std::string::npos);
}

TEST(Conditions, SourceWithoutValueIsRejected) {
    auto c = validConditions();
    c.qualityPreset = Sourced<std::string>{std::nullopt, ValueSource::Manual};
    EXPECT_FALSE(validateConditions(c).ok());
}

TEST(Conditions, ResolutionMustBeCompleteAndInRange) {
    auto c = validConditions();
    c.height = Sourced<int>{};
    EXPECT_FALSE(validateConditions(c).ok());
    c = validConditions();
    c.width = manual(0);
    EXPECT_FALSE(validateConditions(c).ok());
    c = validConditions();
    c.height = manual(16385);
    EXPECT_FALSE(validateConditions(c).ok());
}

TEST(Conditions, CapRules) {
    auto c = validConditions();
    c.capMode = CapMode::Capped;
    EXPECT_FALSE(validateConditions(c).ok()) << "capped without a cap value";
    c.fpsCap = manual(60);
    EXPECT_TRUE(validateConditions(c).ok());
    c.fpsCap = manual(0);
    EXPECT_FALSE(validateConditions(c).ok());
    c = validConditions();
    c.fpsCap = manual(60);  // uncapped but a cap value is present
    EXPECT_FALSE(validateConditions(c).ok());
}

TEST(Conditions, NumericRanges) {
    auto c = validConditions();
    c.renderScale = manual(0.05);
    EXPECT_FALSE(validateConditions(c).ok());
    c = validConditions();
    c.renderScale = manual(std::numeric_limits<double>::quiet_NaN());
    EXPECT_FALSE(validateConditions(c).ok());
    c = validConditions();
    c.warmupSeconds = -1;
    EXPECT_FALSE(validateConditions(c).ok());
    c = validConditions();
    c.targetFps = 0.0;
    EXPECT_FALSE(validateConditions(c).ok());
    c = validConditions();
    c.selectedSegment = TimeSegment{10.0, 5.0};
    EXPECT_FALSE(validateConditions(c).ok());
    c.selectedSegment = TimeSegment{5.0, 10.0};
    EXPECT_TRUE(validateConditions(c).ok());
}

TEST(Conditions, AllIssuesAreReportedTogether) {
    auto c = validConditions();
    c.width = manual(0);
    c.warmupSeconds = -5;
    const auto r = validateConditions(c);
    ASSERT_FALSE(r.ok());
    EXPECT_NE(r.error().technicalDetail.find("width"), std::string::npos);
    EXPECT_NE(r.error().technicalDetail.find("warmup_s"), std::string::npos);
}

TEST(Conditions, JsonRoundTripPreservesEverythingIncludingSources) {
    auto c = validConditions();
    c.capMode = CapMode::Capped;
    c.fpsCap = Sourced<int>{60, ValueSource::Detected};
    c.selectedSegment = TimeSegment{12.5, 300.25};
    c.routeNotes = "Rain, night, ünïcode ✓";
    const nlohmann::json j = c;
    EXPECT_EQ(j["schema"], kConditionsSchema);
    const auto back = j.get<TestConditions>();
    EXPECT_EQ(nlohmann::json(back), j);
    EXPECT_EQ(back.fpsCap.source, ValueSource::Detected);
    EXPECT_EQ(back.routeNotes, c.routeNotes);
}

TEST(Conditions, UnknownSchemaAndEnumValuesAreRejected) {
    nlohmann::json j = TestConditions{};
    j["schema"] = "ludoris.conditions/9.0";
    EXPECT_THROW(j.get<TestConditions>(), std::invalid_argument);
    nlohmann::json k = TestConditions{};
    k["upscaler"] = {{"value", "magic"}, {"source", "manual"}};
    EXPECT_THROW(k.get<TestConditions>(), std::invalid_argument);
}
