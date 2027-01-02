// The game summary over SYNTHETIC recordings. Nothing here is a measurement of a game.
#include "analysis/game/summary.h"

#include <gtest/gtest.h>

#include <algorithm>

namespace ludoris::analysis::game {
namespace {

// `minutes` of stretches, each 5 s at `frameMs` with the given limit; the rendered histogram matches them.
PerformanceModel model(int minutes, double frameMs, Limit limit, double gpuMs = 6.0, double cpuMs = 5.0) {
    PerformanceModel m;
    const int stretches = minutes * 12;
    for (int i = 0; i < stretches; ++i) {
        Stretch s;
        s.seconds = 5;
        s.frameMs = s.presentMs = frameMs;
        s.gpuMs = gpuMs;
        s.cpuMs = cpuMs;
        s.limit = limit;
        m.stretches.push_back(s);
    }
    m.histogram.assign(400, 0);
    m.frames = static_cast<std::int64_t>(minutes * 60.0 * 1000.0 / frameMs);
    m.histogram[static_cast<std::size_t>(frameMs / 0.25)] = m.frames;
    m.seconds = minutes * 60.0;
    m.presents = m.frames;
    return m;
}

RecordingFacts recording(PerformanceModel m) {
    RecordingFacts r;
    r.sessionId = "a";
    r.activeSeconds = m.seconds;
    r.frames = m.presents;
    r.model = std::move(m);
    return r;
}

GameSummary summaryOf(const RecordingFacts& r, double hitchesPerHour = 10, const std::vector<RuleRow>& rules = {}) {
    Numbers n;
    n.seconds = r.activeSeconds;
    n.avgFps = static_cast<double>(r.frames) / r.activeSeconds;
    n.stuttersPerHour = hitchesPerHour;
    return summarise({&r}, n, rules);
}

const PartState* part(const GameSummary& s, const std::string& name) {
    for (const auto& p : s.parts)
        if (p.part == name) return &p;
    return nullptr;
}

bool says(const std::vector<std::string>& lines, const std::string& text) {
    return std::any_of(lines.begin(), lines.end(), [&](const std::string& l) { return l.find(text) != std::string::npos; });
}

TEST(Summary, TheStallRateSaysHowMuchOfTheTimeThePictureStalled) {
    const auto r = recording(model(20, 8.0, Limit::Gpu));
    Numbers n;
    n.seconds = r.activeSeconds;
    n.avgFps = 125;
    n.stuttersPerHour = 80;
    n.stallShare = 0.0009;
    n.longestStallMs = 490;
    EXPECT_TRUE(says(summarise({&r}, n, {}).howItRuns,
                     "Stall rate 0.09 % of the time (about 3 seconds an hour); longest stall 490 ms"));
    n.longestStallMs = 33'944;
    EXPECT_TRUE(says(summarise({&r}, n, {}).howItRuns, "longest stall 33.9 s"));
    n.stallShare = 0.00001;
    EXPECT_TRUE(says(summarise({&r}, n, {}).howItRuns, "Stall rate under 0.01 % of the time (about a second or less an hour)"));
    n.stallShare = 0.0;
    n.longestStallMs.reset();
    EXPECT_TRUE(says(summarise({&r}, n, {}).howItRuns, "the picture never stalled"));
    n.stallShare.reset();
    EXPECT_FALSE(says(summarise({&r}, n, {}).howItRuns, "Stall rate"));
}

TEST(Summary, ARecordingWithoutAModelGivesNoSummary) {
    RecordingFacts r;
    r.activeSeconds = 600;
    EXPECT_FALSE(summarise({&r}, Numbers{}, {}).available);
}

TEST(Summary, AGraphicsBoundGameThatReachesItsCapIsNotABottleneck) {
    auto r = recording(model(20, 8.0, Limit::Gpu, 7.9, 3.0));   // 125 FPS
    r.capFps = 120;
    r.capSource = "game_settings";
    const auto s = summaryOf(r);
    ASSERT_TRUE(s.available);
    EXPECT_EQ(s.label, "mostly_gpu");
    EXPECT_EQ(s.goal.source, "game_settings");
    EXPECT_TRUE(*s.meetsGoal);
    EXPECT_EQ(s.headline, "MOSTLY GPU-BOUND \xC2\xB7 MEETS YOUR GOAL OF 120 FPS");
    ASSERT_NE(part(s, "gpu"), nullptr);
    EXPECT_EQ(part(s, "gpu")->kind, PartState::Kind::Pace);
    EXPECT_TRUE(says(s.explanation, "Nothing is a bottleneck"));
    EXPECT_TRUE(s.holdsBack.empty());
}

TEST(Summary, ThePartLimitingTheStretchesBelowTheGoalIsTheBottleneck) {
    auto m = model(20, 10.0, Limit::Gpu, 9.8, 3.0);             // 100 FPS most of the time
    for (std::size_t i = 0; i < m.stretches.size() / 3; ++i) m.stretches[i].frameMs = m.stretches[i].presentMs = 8.0;
    auto r = recording(m);
    r.capFps = 120;
    r.capSource = "driver_profile";
    const auto s = summaryOf(r);
    EXPECT_EQ(s.goal.source, "driver_profile");
    EXPECT_FALSE(*s.meetsGoal);
    ASSERT_NE(part(s, "gpu"), nullptr);
    EXPECT_EQ(part(s, "gpu")->kind, PartState::Kind::Bottleneck);
    EXPECT_EQ(part(s, "cpu"), nullptr);
    EXPECT_TRUE(says(s.holdsBack, "Bottleneck"));
    EXPECT_TRUE(says(s.worthTrying, "render resolution"));
}

TEST(Summary, ACapThePcNeverReachesIsSetAside) {
    auto r = recording(model(20, 10.0, Limit::Gpu));            // 100 FPS
    r.capFps = 300;
    r.capSource = "game_settings";
    const auto s = summaryOf(r);
    EXPECT_FALSE(s.goal.fps);
    EXPECT_EQ(s.goal.source, "none");
    EXPECT_NE(s.goal.note.find("cap of 300"), std::string::npos);
    EXPECT_FALSE(s.meetsGoal);
}

TEST(Summary, ACapSeenInTheFramesIsTheGoalEvenWhenNoSettingStatesIt) {
    auto m = model(20, 16.67, Limit::Cap, 4.0, 3.0);
    for (auto& st : m.stretches) st.capRate = 60;
    const auto s = summaryOf(recording(m));
    EXPECT_EQ(s.goal.source, "measured_cap");
    EXPECT_DOUBLE_EQ(*s.goal.fps, 60);
    EXPECT_EQ(s.label, "capped");
    EXPECT_TRUE(*s.meetsGoal);
}

TEST(Summary, VSyncMakesTheRefreshRateTheGoal) {
    auto r = recording(model(20, 7.0, Limit::Gpu));             // 143 FPS
    r.vsyncOn = true;
    r.refreshHz = 144;
    const auto s = summaryOf(r);
    EXPECT_EQ(s.goal.source, "vsync");
    EXPECT_TRUE(*s.meetsGoal);
}

TEST(Summary, WithoutACapTheAnswerIsHowSteadyTheRateIs) {
    const auto smooth = summaryOf(recording(model(20, 7.0, Limit::Gpu)), 20);
    EXPECT_EQ(smooth.grade, "smooth");
    EXPECT_FALSE(smooth.goal.fps);
    EXPECT_NE(smooth.headline.find("SMOOTH"), std::string::npos);
    EXPECT_NEAR(*smooth.steadyFps, 1000.0 / 7.125, 0.1);

    EXPECT_EQ(summaryOf(recording(model(20, 7.0, Limit::Gpu)), 120).grade, "some_hitches");
    EXPECT_EQ(summaryOf(recording(model(20, 7.0, Limit::Gpu)), 400).grade, "rough");

    auto uneven = model(20, 7.0, Limit::Gpu);                   // 2 % of frames at 40 ms
    uneven.histogram[static_cast<std::size_t>(40.0 / 0.25)] = uneven.frames / 50;
    uneven.slowFrames = 100;
    uneven.slowGpu = 90;
    const auto rough = summaryOf(recording(uneven), 20);
    EXPECT_EQ(rough.grade, "rough");
    EXPECT_EQ(part(rough, "gpu")->kind, PartState::Kind::Bottleneck);
    EXPECT_EQ(part(rough, "gpu")->text.find("Sets the pace"), std::string::npos);
    EXPECT_TRUE(says(rough.worthTrying, "frame cap near"));
}

TEST(Summary, ShaderHitchesAreNamedRatherThanBlamedOnTheProcessor) {
    auto m = model(20, 7.0, Limit::Gpu);
    m.histogram[static_cast<std::size_t>(40.0 / 0.25)] = m.frames / 50;
    m.slowFrames = 100;
    m.slowCpu = 100;
    auto r = recording(m);
    r.rules.push_back({"D08", "Shader stall", "triggered", "", "possible", "info", "", 0.5});
    RuleRow row;
    row.ruleId = "D08";
    row.triggered = 1;
    row.confidence = "possible";
    const auto s = summaryOf(r, 20, {row});
    EXPECT_EQ(part(s, "cpu"), nullptr);
    EXPECT_TRUE(says(s.holdsBack, "shaders being built"));
    EXPECT_TRUE(says(s.explanation, "shaders being built"));
}

TEST(Summary, EachPartsShareDecidesTheLabel) {
    auto m = model(20, 8.0, Limit::Gpu);
    for (std::size_t i = 0; i < m.stretches.size(); ++i)
        m.stretches[i].limit = i % 10 < 4 ? Limit::Gpu : i % 10 < 7 ? Limit::Cpu : Limit::None;
    const auto mixed = summaryOf(recording(m));
    EXPECT_EQ(mixed.label, "mixed");
    EXPECT_EQ(mixed.splitLine.find("Graphics card 40 %"), 0u);
    EXPECT_EQ(summaryOf(recording(model(20, 8.0, Limit::Cpu))).label, "mostly_cpu");
    EXPECT_EQ(summaryOf(recording(model(20, 8.0, Limit::None))).label, "none");
}

TEST(Summary, FrameGenerationShowsBothRatesAndJudgesTheRenderedOne) {
    auto m = model(20, 10.0, Limit::Gpu, 9.8, 3.0);             // 100 rendered
    m.presents = m.frames * 2;
    for (std::size_t i = 0; i < m.stretches.size() / 3; ++i) m.stretches[i].frameMs = 9.0, m.stretches[i].presentMs = 4.5;
    for (std::size_t i = m.stretches.size() / 3; i < m.stretches.size(); ++i) m.stretches[i].presentMs = 5.0;
    auto r = recording(m);
    r.frames = m.presents;                                      // 200 presented
    r.capFps = 110;
    r.capSource = "game_settings";
    const auto s = summaryOf(r);
    EXPECT_TRUE(s.frameGeneration);
    EXPECT_NEAR(*s.renderedFps, 100, 0.5);
    EXPECT_NEAR(*s.shownFps, 200, 0.5);
    EXPECT_TRUE(says(s.howItRuns, "200 FPS shown, about 100 rendered"));
    EXPECT_FALSE(s.goal.againstShown);
    EXPECT_FALSE(*s.meetsGoal);
}

TEST(Summary, AFullVideoMemoryIsRedOnlyWhenTheGameStruggles) {
    auto r = recording(model(20, 7.0, Limit::Gpu));
    r.telemetry.vramPeakBytes = 95;
    r.telemetry.vramTotalBytes = 100;
    EXPECT_EQ(part(summaryOf(r, 10), "gpu")->kind, PartState::Kind::Watch);
    const auto struggling = summaryOf(r, 400);
    EXPECT_EQ(part(struggling, "gpu")->kind, PartState::Kind::WeakLink);
    EXPECT_TRUE(says(struggling.holdsBack, "Video memory 95 % full"));
}

TEST(Summary, APartBelowItsRatingIsAmberAndListedButNeverAlarming) {
    auto r = recording(model(20, 7.0, Limit::Gpu));
    r.hardware.push_back({"pcie", "gpu", HardwareCheck::State::Below, "Graphics card link x8 of x16", "Check the motherboard manual."});
    r.hardware.push_back({"refresh", "display", HardwareCheck::State::Ok, "Screen at its highest 144 Hz", ""});
    const auto s = summaryOf(r, 10);
    ASSERT_NE(part(s, "gpu"), nullptr);
    EXPECT_EQ(part(s, "gpu")->kind, PartState::Kind::Below);
    EXPECT_EQ(part(s, "display"), nullptr);
    EXPECT_EQ(s.yourHardware.size(), 2u);
    EXPECT_TRUE(says(s.holdsBack, "x8 of x16"));
    EXPECT_TRUE(says(s.worthTrying, "motherboard manual"));
}

TEST(Summary, CeilingsComeFromTheTimeEachPartTookAndMissingThreadsLeaveOnlyALowerBound) {
    auto m = model(20, 8.0, Limit::Gpu, 7.8, 5.0);
    auto s = summaryOf(recording(m));
    EXPECT_NEAR(*s.ceilings.gpu, 1000.0 / 7.8, 0.1);
    EXPECT_NEAR(*s.ceilings.cpuLow, 200, 0.1);
    EXPECT_FALSE(s.ceilings.cpuHigh);
    EXPECT_FALSE(s.ceilings.efficiency);
    EXPECT_TRUE(says(s.canDo, "at least 200 FPS (threads were not sampled)"));
    for (auto& st : m.stretches) st.threadCores = 0.5;
    s = summaryOf(recording(m));
    EXPECT_NEAR(*s.ceilings.cpuHigh, 250, 0.5);
    EXPECT_NEAR(*s.ceilings.efficiency, 125.0 / (1000.0 / 7.8), 0.01);
    EXPECT_TRUE(says(s.canDo, "likely 200 to 250 FPS"));
    EXPECT_TRUE(says(s.howSure, "processor side is a range"));
}

TEST(Summary, TheProcessorSideIsCalledARangeOnlyWhenOneIsShown) {
    auto m = model(20, 8.0, Limit::Cpu, 2.0, 5.0);              // 200 FPS from the time the processor took
    EXPECT_TRUE(says(summaryOf(recording(m)).howSure, "only a lower bound"));
    for (auto& st : m.stretches) st.threadCores = 0.62;         // 202 FPS from the busiest thread: too close for a range
    const auto one = summaryOf(recording(m));
    EXPECT_TRUE(says(one.canDo, "Processor side: about 200 FPS"));
    EXPECT_TRUE(says(one.howSure, "processor figure is approximate"));
    EXPECT_FALSE(says(one.howSure, "range"));
}

TEST(Summary, WhatHoldsAGameBackSaysInHowManyRecordingsItWasSeen) {
    auto r = recording(model(20, 8.0, Limit::Gpu));
    r.rules.push_back({"D07", "Wait stall", "triggered", "", "possible", "info", "", 0.5});
    RuleRow row;
    row.ruleId = "D07";
    row.confidence = "possible";
    const auto line = [&](int triggered, int evaluated, int total) {
        row.triggered = triggered;
        row.evaluated = evaluated;
        row.total = total;
        const auto s = summaryOf(r, 10, {row});
        return s.holdsBack.empty() ? std::string() : s.holdsBack.back();
    };
    EXPECT_NE(line(1, 12, 12).find("(possible, in 1 of 12 recordings)"), std::string::npos);
    EXPECT_NE(line(2, 2, 12).find("(possible, in 2 of the 2 recordings that could be checked)"), std::string::npos);
    EXPECT_NE(line(1, 1, 12).find("(possible, in the 1 recording that could be checked)"), std::string::npos);
    EXPECT_NE(line(1, 1, 1).find("itself (possible)"), std::string::npos);
}

TEST(Summary, ACardBelowItsHighestClockGivesAtLeastThatCeiling) {
    auto m = model(20, 8.0, Limit::Cpu, 2.0, 7.8);
    for (auto& st : m.stretches) st.gpuClockMhz = 1500;
    EXPECT_TRUE(summaryOf(recording(m)).ceilings.gpuAtLeast);
    for (auto& st : m.stretches) st.gpuUtil = 99.0;
    EXPECT_FALSE(summaryOf(recording(m)).ceilings.gpuAtLeast);
}

TEST(Summary, TemperaturesAndPowerAreListedAndTheProcessorTemperatureIsNeverInvented) {
    auto r = recording(model(20, 8.0, Limit::Gpu));
    r.telemetry.gpuTempAvg = 60;
    r.telemetry.gpuTempMax = 70;
    r.telemetry.gpuPowerAvg = 300;
    r.telemetry.gpuPowerLimit = 320;
    r.telemetry.heldPowerShare = 0.4;
    r.telemetry.heldHeatShare = 0.0;
    const auto s = summaryOf(r);
    EXPECT_TRUE(says(s.temperature, "60 \xC2\xB0""C (70 \xC2\xB0""C highest)"));
    EXPECT_TRUE(says(s.temperature, "300 W of 320 W, at the power limit 40 % of the time"));
    EXPECT_TRUE(says(s.temperature, "never slowed by heat"));
    EXPECT_TRUE(says(s.temperature, "Processor temperature: not measured"));
    EXPECT_FALSE(says(s.temperature, "Processor power"));
}

TEST(Summary, AFullThreadIsNotHeldAgainstAGameThatRunsWell) {
    auto r = recording(model(20, 8.0, Limit::Cpu, 2.0, 7.8));
    r.rules.push_back({"D03", "One thread near a full core", "triggered", "", "possible", "info", "", 0.5});
    RuleRow row;
    row.ruleId = "D03";
    row.triggered = 1;
    row.confidence = "possible";
    EXPECT_FALSE(says(summaryOf(r, 10, {row}).holdsBack, "processor core"));
    EXPECT_TRUE(says(summaryOf(r, 400, {row}).holdsBack, "processor core"));
}

TEST(Summary, HitchRatesAreSaidInPlainWords) {
    EXPECT_EQ(hitchRate(0), "Almost no hitches");
    EXPECT_EQ(hitchRate(180), "About one hitch every 20 seconds");
    EXPECT_EQ(hitchRate(60), "About one hitch a minute");
    EXPECT_EQ(hitchRate(10), "About one hitch every 6 minutes");
}

}  // namespace
}  // namespace ludoris::analysis::game
