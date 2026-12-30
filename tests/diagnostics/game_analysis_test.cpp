// The answer about a game from all its recordings, over SYNTHETIC recordings. Every number here is test input.
#include "analysis/game/game_analysis.h"
#include "analysis/game/patterns.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>

namespace {

using namespace ludoris::analysis;
using namespace ludoris::analysis::game;

// A recording of `seconds` at `ms` a frame on one setup.
RecordingFacts recording(const std::string& id, std::int64_t start, double ms, double seconds) {
    RecordingFacts r;
    r.sessionId = id;
    r.startUtc = start;
    r.activeSeconds = seconds;
    r.frames = static_cast<std::int64_t>(std::llround(seconds * 1000.0 / ms));
    r.histogram.assign(400, 0);
    r.histogram[static_cast<std::size_t>(ms / 0.25)] = r.frames;
    r.fields = {{field::kBuild, "b1"}, {field::kResolution, "3840x2160"}, {field::kGpu, "card"}, {field::kGpuDriver, "600.00"}};
    r.pace = "gpu";
    return r;
}

RuleSeen rule(const std::string& id, const std::string& state, const std::string& confidence = "possible") {
    return {id, "Rule " + id, state, "c", confidence, "warning", "plain", state == "triggered" ? 0.5 : 0.0};
}

const RuleRow* row(const GameAnalysis& a, const std::string& id) {
    for (const auto& r : a.rules)
        if (r.ruleId == id) return &r;
    return nullptr;
}

bool has(const std::vector<Item>& items, const std::string& id) {
    return std::any_of(items.begin(), items.end(), [&](const Item& i) { return i.id == id; });
}

TEST(GameAnalysis, TheAverageIsAllFramesOverAllTimeNotAMeanOfAverages) {
    // 100 fps for 200 s and 50 fps for 1000 s: 70,000 frames over 1,200 s, not (100 + 50) / 2.
    const auto a = analyzeGame({recording("a", 1, 10.0, 200), recording("b", 2, 20.0, 1000)});
    ASSERT_TRUE(a.numbers.avgFps);
    EXPECT_NEAR(*a.numbers.avgFps, 70000.0 / 1200.0, 1e-6);
    EXPECT_NEAR(*a.numbers.lowestAvgFps, 50.0, 1e-6);
    EXPECT_NEAR(*a.numbers.highestAvgFps, 100.0, 1e-6);
    EXPECT_EQ(a.numbers.recordings, 2);
    ASSERT_EQ(a.trend.size(), 2u);
    EXPECT_EQ(a.trend.front().sessionId, "a");   // oldest first
}

TEST(GameAnalysis, PooledPercentilesAreThoseOfAllFramesWithinTheBinWidth) {
    auto a = recording("a", 1, 10.0, 300);
    auto b = recording("b", 2, 10.0, 300);
    // 2 % of b's frames take 30 ms: the pooled 99th percentile is one of them.
    const auto slow = b.frames / 25;
    b.histogram[static_cast<std::size_t>(10.0 / 0.25)] -= slow;
    b.histogram[static_cast<std::size_t>(30.0 / 0.25)] += slow;
    const auto out = analyzeGame({a, b});
    ASSERT_TRUE(out.numbers.p99Ms && out.numbers.p50Ms);
    EXPECT_NEAR(*out.numbers.p99Ms, 30.0, 0.25);
    EXPECT_NEAR(*out.numbers.p50Ms, 10.0, 0.25);
    EXPECT_NEAR(*out.numbers.onePercentLowFps, 1000.0 / *out.numbers.p99Ms, 1e-9);
}

TEST(GameAnalysis, ABuildDriverSettingsOrHardwareChangeStartsANewSetup) {
    for (const char* changed : {field::kBuild, field::kGpuDriver, field::kResolution, field::kGpu}) {
        auto old = recording("old", 1, 10.0, 600);
        old.fields[changed] = "other";
        const auto a = analyzeGame({old, recording("new", 2, 10.0, 600)});
        ASSERT_EQ(a.setups.size(), 2u) << changed;
        EXPECT_EQ(a.setups[0].sessions, std::vector<std::string>{"new"}) << changed;
        ASSERT_EQ(a.setups[1].differences.size(), 1u);
        EXPECT_EQ(a.setups[1].differences[0].field, changed);
        EXPECT_EQ(a.numbers.recordings, 1) << "the numbers describe the current setup";
        EXPECT_FALSE(a.whatChanged.empty());
    }
    // The system's build number and the collector's details do not split recordings.
    auto old = recording("old", 1, 10.0, 600);
    old.fields[field::kOsBuild] = "10.0.1";
    old.fields[field::kCollector] = "other";
    EXPECT_EQ(analyzeGame({old, recording("new", 2, 10.0, 600)}).setups.size(), 1u);
}

TEST(GameAnalysis, UnknownSettingsJoinWhereEverythingKnownAgreesAndAreSaidToBeUnstated) {
    auto unstated = recording("a", 1, 10.0, 600);
    unstated.fields.erase(field::kResolution);
    const auto a = analyzeGame({unstated, recording("b", 2, 10.0, 600)});
    ASSERT_EQ(a.setups.size(), 1u);
    EXPECT_FALSE(a.setups[0].settingsStated);
    const auto all = analyzeGame({unstated, recording("b", 2, 10.0, 600)}, {SetupChoice::Kind::All, 0});
    EXPECT_FALSE(all.shown);
}

TEST(GameAnalysis, FindingsAreRecurringOccasionalSeenOnceOrNotSeen) {
    std::vector<RecordingFacts> all;
    for (int i = 0; i < 6; ++i) {
        auto r = recording("r" + std::to_string(i), i, 10.0, 600);
        r.rules = {rule("D01", i < 4 ? "triggered" : "not_triggered", i == 0 ? "likely" : "possible"),
                   rule("D04", i < 2 ? "triggered" : "not_triggered"),
                   rule("D06", i == 0 ? "triggered" : "not_triggered"),
                   rule("D07", "not_triggered"),
                   rule("D08", "not_evaluable")};
        all.push_back(r);
    }
    const auto a = analyzeGame(all);
    ASSERT_NE(row(a, "D01"), nullptr);
    EXPECT_EQ(row(a, "D01")->status, RuleStatus::Recurring);
    EXPECT_EQ(row(a, "D01")->confidence, "possible") << "the most common, never the best one";
    EXPECT_EQ(row(a, "D01")->triggered, 4);
    EXPECT_EQ(row(a, "D04")->status, RuleStatus::Occasional);
    EXPECT_EQ(row(a, "D06")->status, RuleStatus::SeenOnce);
    EXPECT_EQ(row(a, "D07")->status, RuleStatus::NotSeen);
    EXPECT_EQ(row(a, "D08")->status, RuleStatus::CannotCheck);
    ASSERT_EQ(a.weaknesses.size(), 1u);
    EXPECT_EQ(a.weaknesses[0].id, "D01");
    EXPECT_NE(a.weaknesses[0].text.find("in 4 of 6 recordings"), std::string::npos);
    EXPECT_EQ(a.paceBy, "gpu");
    EXPECT_EQ(a.paceCount, 6);
    EXPECT_EQ(a.openQuestion, "gpu_limit");
    ASSERT_GE(a.verdict.size(), 3u);
    EXPECT_NE(a.verdict[0].find("Across 6 recordings (1 h 0 min)"), std::string::npos) << a.verdict[0];
}

TEST(GameAnalysis, AFindingThatStopsAfterAChangeIsSaidToBeGone) {
    std::vector<RecordingFacts> all;
    for (int i = 0; i < 4; ++i) {
        auto r = recording("r" + std::to_string(i), i, 10.0, 600);
        r.fields[field::kGpuDriver] = i < 2 ? "590.00" : "600.00";
        r.rules = {rule("D06", i < 2 ? "triggered" : "not_triggered")};
        all.push_back(r);
    }
    const auto a = analyzeGame(all);
    ASSERT_NE(row(a, "D06"), nullptr);
    EXPECT_EQ(row(a, "D06")->status, RuleStatus::GoneAfterChange);
    EXPECT_TRUE(std::any_of(a.whatChanged.begin(), a.whatChanged.end(),
                            [](const std::string& s) { return s == "No longer seen: Rule D06."; }));
    EXPECT_TRUE(std::any_of(a.whatChanged.begin(), a.whatChanged.end(),
                            [](const std::string& s) { return s == "Graphics driver changed: 590.00 before, 600.00 now."; }));
}

TEST(GameAnalysis, StrengthsNeedEnoughRecordedTimeAndNoRecurringFindingAgainstThem) {
    auto one = recording("a", 1, 10.0, 600);
    one.measured.vramPeakShare = 0.5;
    const auto early = analyzeGame({one});
    EXPECT_TRUE(early.strengths.empty());
    EXPECT_EQ(early.strengthsNote, "Too little recorded to name strengths yet.");
    EXPECT_NE(early.verdict[0].find("Based on one recording"), std::string::npos);

    std::vector<RecordingFacts> all;
    for (int i = 0; i < 2; ++i) {
        auto r = recording("r" + std::to_string(i), i, 10.0, 1800);
        r.measured = {0.4, 3.0, 16, 0.5, 0.4, false, 0.999};
        r.rules = {rule("D06", "not_triggered"), rule("D09", "not_triggered"), rule("D14", "not_triggered")};
        all.push_back(r);
    }
    const auto a = analyzeGame(all);
    for (const char* id : {"even_pacing", "rare_stutters", "all_frames_shown", "cpu_headroom", "vram_headroom", "ram_headroom",
                           "steady_memory", "no_storage_stalls", "no_thermal", "no_decay"})
        EXPECT_TRUE(has(a.strengths, id)) << id;

    for (auto& r : all) r.rules.push_back(rule("D02", "triggered"));
    all[0].measured.vramPeakShare = 0.95;
    all[1].measured.heatOrHardwareSlowdown = true;
    all[0].measured.shownShare = 0.9;
    all[0].stutters = 100;
    const auto worse = analyzeGame(all);
    EXPECT_FALSE(has(worse.strengths, "cpu_headroom")) << "a recurring processor limit speaks against it";
    EXPECT_FALSE(has(worse.strengths, "vram_headroom"));
    EXPECT_FALSE(has(worse.strengths, "no_thermal"));
    EXPECT_FALSE(has(worse.strengths, "all_frames_shown"));
    EXPECT_FALSE(has(worse.strengths, "rare_stutters"));
    // Without thread figures nothing is claimed about the processor.
    for (auto& r : all) { r.rules.clear(); r.measured.busiestThreadP95.reset(); }
    EXPECT_FALSE(has(analyzeGame(all).strengths, "cpu_headroom"));
}

TEST(GameAnalysis, ShortLeftOutImportedAndDetailedRecordingsAreKeptApart) {
    auto brief = recording("brief", 4, 10.0, 60);
    auto mine = recording("mine", 3, 10.0, 600);
    auto left = recording("left", 2, 5.0, 600);
    left.leftOutByPlayer = true;
    auto other = recording("other", 5, 5.0, 600);
    other.imported = true;
    auto detailed = recording("detailed", 6, 12.5, 600);
    detailed.detailed = true;
    const auto a = analyzeGame({brief, mine, left, other, detailed});
    ASSERT_EQ(a.setups.size(), 2u);
    EXPECT_FALSE(a.setups[0].detailed) << "a detailed run is a follow-up, not the current setup";
    EXPECT_EQ(a.numbers.recordings, 1);
    EXPECT_NEAR(*a.numbers.avgFps, 100.0, 1e-6);
    ASSERT_EQ(a.leftOut.size(), 2u);
    EXPECT_EQ(a.otherPcs, std::vector<std::string>{"other"});
    const auto none = analyzeGame({brief});
    EXPECT_TRUE(none.setups.empty());
    EXPECT_FALSE(none.numbers.avgFps);
    EXPECT_TRUE(none.verdict.empty());
}

TEST(StutterPatterns, EvenSpacingIsFoundAndUnevenOrFewStuttersAreNot) {
    std::vector<double> regular, uneven;
    for (int i = 0; i < 10; ++i) regular.push_back(61.0 * i + (i % 2 ? 0.8 : -0.8));
    for (int i = 0; i < 10; ++i) uneven.push_back(i * i * 7.0);
    const auto spacing = regularSpacing(regular);
    ASSERT_TRUE(spacing);
    EXPECT_NEAR(spacing->periodSeconds, 61.0, 2.0);
    EXPECT_FALSE(regularSpacing(uneven));
    EXPECT_FALSE(regularSpacing({1.0, 62.0, 123.0, 184.0})) << "too few to tell";
    EXPECT_FALSE(regularSpacing({1, 2, 3, 4, 5, 6})) << "closer than ten seconds";

    auto r = recording("a", 1, 10.0, 600);
    r.stutterSeconds = regular;
    r.stutters = 10;
    GameContext unreal{"unreal", false};
    const auto a = analyzeGame({r}, {}, {}, unreal);
    ASSERT_EQ(a.patterns.size(), 1u);
    EXPECT_NE(a.patterns[0].find("garbage collection"), std::string::npos);
    EXPECT_NE(a.patterns[0].find("(possible)"), std::string::npos);
    const auto other = analyzeGame({r});
    ASSERT_EQ(other.patterns.size(), 1u);
    EXPECT_EQ(other.patterns[0].find("garbage"), std::string::npos) << "a timer is not named for an unknown engine";
}

TEST(StutterPatterns, StuttersThatMeetMemoryBeingFreedPointToCollectionInUnity) {
    auto r = recording("a", 1, 10.0, 600);
    std::vector<std::pair<double, double>> memory;
    for (int s = 0; s < 600; ++s) memory.emplace_back(s, s % 100 == 50 ? 3.0e9 : 4.0e9);
    r.privateBytes = memory;
    r.stutterSeconds = {50.5, 150.2, 250.9, 350.1, 450.4};
    r.stutters = 5;
    const auto a = analyzeGame({r}, {}, {}, {"unity", false});
    EXPECT_TRUE(std::any_of(a.patterns.begin(), a.patterns.end(), [](const std::string& p) { return p.find("Unity's garbage") != std::string::npos; }));
}

TEST(StutterPatterns, ShaderWarmUpIsSeenWhenTheFirstPlayStuttersMoreAndItsCacheGrew) {
    auto first = recording("first", 1, 10.0, 600);
    first.stutters = 30;                    // 180 an hour
    first.shaderCacheGrowth = 200.0 * 1024 * 1024;
    auto second = recording("second", 2, 10.0, 600);
    second.stutters = 2;                    // 12 an hour
    second.shaderCacheGrowth = 0.0;
    const auto a = analyzeGame({first, second});
    ASSERT_FALSE(a.patterns.empty());
    EXPECT_NE(a.patterns[0].find("from 180 to 12 an hour"), std::string::npos) << a.patterns[0];

    second.shaderCacheGrowth = 200.0 * 1024 * 1024;   // the caches kept growing: not warm-up
    EXPECT_TRUE(analyzeGame({first, second}).patterns.empty());
    second.shaderCacheGrowth = 0.0;
    second.fields[field::kBuild] = "b2";              // another build is not compared
    EXPECT_TRUE(analyzeGame({first, second}).patterns.empty());
}

}  // namespace
