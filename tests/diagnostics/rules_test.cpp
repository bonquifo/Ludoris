// D01-D15: positive, negative and missing-data fixtures plus the counterexamples of MASTER_PLAN B4. Every window here is a
// SYNTHETIC fixture built in the test; nothing is a measurement.
#include "analysis/rules/rules.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <functional>

namespace ludoris::analysis {
namespace {

constexpr std::int64_t kWin = 5'000'000'000;

struct Fixture {
    std::vector<WindowFeatures> windows;
    std::vector<HitchContext> hitches;
    SessionContext session;
    RulesConfig config;

    Fixture() {
        session.hasFrames = true;
        session.attributionVerified = true;
        session.activeSeconds = 100.0;
        session.gpuBusyRatioMedian = 0.7;
        for (int i = 0; i < 10; ++i) {
            WindowFeatures w;
            w.index = i;
            w.startNs = i * kWin;
            w.endNs = (i + 1) * kWin;
            w.evaluable = true;
            w.frames = 300;
            w.medianMs = 16.7;
            windows.push_back(w);
        }
    }
    void each(const std::function<void(WindowFeatures&)>& f) {
        for (auto& w : windows) f(w);
    }
    RuleOutcome run(const std::string& rule) const {
        for (auto& r : evaluateRules(RuleInputs{windows, hitches, session, config}))
            if (r.ruleId == rule) return r;
        ADD_FAILURE() << "no rule " << rule;
        return {};
    }
    static HitchContext hitch(int second, double peakMs = 80.0) {
        HitchContext h;
        h.startNs = second * 1'000'000'000LL;
        h.endNs = h.startNs + static_cast<std::int64_t>(peakMs * 1e6);
        h.peakMs = peakMs;
        return h;
    }
};

Fixture gpuBound() {
    Fixture f;
    f.each([](WindowFeatures& w) { w.gpuBusyRatio = 0.96; w.cpuBusyRatio = 0.4; w.gpuUtilPercent = 98; });
    return f;
}
Fixture cpuBound() {
    Fixture f;
    f.each([](WindowFeatures& w) { w.gpuBusyRatio = 0.4; w.cpuBusyRatio = 0.97; w.gpuUtilPercent = 45; w.slow = true; });
    return f;
}

TEST(Rules, ReturnsAllFifteenRulesInOrder) {
    const Fixture f;
    const auto all = evaluateRules(RuleInputs{f.windows, f.hitches, f.session, f.config});
    ASSERT_EQ(all.size(), 16u);
    for (int i = 0; i < 15; ++i) EXPECT_EQ(all[static_cast<std::size_t>(i)].ruleId, (i < 9 ? "D0" : "D") + std::to_string(i + 1));
}

TEST(Rules, NoDataIsNeverNotTriggeredForSignalRules) {
    const Fixture f;   // frames but no GPU, sensor or trace signals at all
    for (const char* id : {"D01", "D02", "D03", "D04", "D05", "D09", "D10", "D11", "D12"})
        EXPECT_EQ(f.run(id).state, RuleState::NotEvaluable) << id;
    Fixture empty;
    empty.windows.clear();
    empty.session.hasFrames = false;
    for (const char* id : {"D01", "D02", "D06", "D07", "D11"}) {
        const auto r = empty.run(id);
        EXPECT_EQ(r.state, RuleState::NotEvaluable) << id;
        EXPECT_EQ(r.confidence, Confidence::Unavailable) << id;
        EXPECT_FALSE(r.reason.empty()) << id;
    }
    EXPECT_EQ(sessionClass(empty.windows, empty.config), "unavailable");
}

TEST(Rules, D01GpuBoundIsPossibleNeverLikelyFromOneRun) {
    const auto r = gpuBound().run("D01");
    EXPECT_EQ(r.state, RuleState::Triggered);
    EXPECT_EQ(r.classification, "gpu_limited");
    EXPECT_EQ(r.confidence, Confidence::Possible);
    EXPECT_FALSE(r.evidence.empty());
    EXPECT_FALSE(r.retest.empty());
    EXPECT_EQ(sessionClass(gpuBound().windows, RulesConfig{}), "gpu_limited");
}

TEST(Rules, D01NotTriggeredAndMissingData) {
    auto low = gpuBound();
    low.each([](WindowFeatures& w) { w.gpuUtilPercent = 60; });
    EXPECT_EQ(low.run("D01").state, RuleState::NotTriggered);
    auto noBusy = gpuBound();
    noBusy.each([](WindowFeatures& w) { w.gpuBusyRatio.reset(); });
    EXPECT_EQ(noBusy.run("D01").state, RuleState::NotEvaluable);
    auto unverified = gpuBound();
    unverified.session.attributionVerified = false;
    EXPECT_EQ(unverified.run("D01").state, RuleState::NotEvaluable);
}

// Counterexample: a capped session is never D01, whatever the utilization says.
TEST(Rules, CappedSessionIsNeverGpuLimited) {
    auto f = gpuBound();
    f.session.capMode = CapMode::Capped;
    f.session.capFps = 60.0;
    f.each([](WindowFeatures& w) { w.configuredCapShare = 0.98; w.gpuBusyRatio = 0.88; });
    EXPECT_NE(f.run("D01").state, RuleState::Triggered);
    EXPECT_EQ(sessionClass(f.windows, f.config), "capped");
    const auto cap = f.run("D11");
    EXPECT_EQ(cap.state, RuleState::Triggered);
    EXPECT_EQ(cap.classification, "capped");
    EXPECT_EQ(cap.confidence, Confidence::Observed);
}

// Counterexample: GPU use by another workload lowers D01 confidence.
TEST(Rules, UnrelatedGpuWorkloadLowersD01Confidence) {
    auto f = gpuBound();
    f.each([](WindowFeatures& w) { w.otherGpuPercent = 45; });
    const auto r = f.run("D01");
    EXPECT_EQ(r.confidence, Confidence::Inconclusive);
    EXPECT_TRUE(std::any_of(r.evidence.begin(), r.evidence.end(), [](const RuleEvidence& e) { return !e.supporting; }));
    EXPECT_EQ(f.run("D12").state, RuleState::Triggered);
}

TEST(Rules, D02CpuSideNeedsCorroboration) {
    const auto r = cpuBound().run("D02");
    EXPECT_EQ(r.state, RuleState::Triggered);
    EXPECT_EQ(r.classification, "cpu_side");
    EXPECT_EQ(r.confidence, Confidence::Possible);
    EXPECT_EQ(r.plain.find("upgrade"), std::string::npos);
    auto idle = cpuBound();
    idle.each([](WindowFeatures& w) { w.cpuBusyRatio = 0.3; });     // GPU waiting but no CPU-side signal
    EXPECT_EQ(idle.run("D02").state, RuleState::NotTriggered);
    auto none = cpuBound();
    none.each([](WindowFeatures& w) { w.cpuBusyRatio.reset(); });
    EXPECT_EQ(none.run("D02").state, RuleState::NotEvaluable);
}

TEST(Rules, UndeclaredEvenPacingIsAPossibleCapNotACpuLimit) {
    auto f = cpuBound();
    f.each([](WindowFeatures& w) { w.pacingShare = 0.97; w.pacingRateFps = 60; });
    EXPECT_NE(f.run("D02").state, RuleState::Triggered);
    const auto cap = f.run("D11");
    EXPECT_EQ(cap.classification, "possible_cap");
    EXPECT_EQ(cap.confidence, Confidence::Possible);
}

TEST(Rules, ADeclaredCapWithoutAValueBlocksTheLimitRules) {
    auto f = gpuBound();
    f.session.capMode = CapMode::Capped;
    EXPECT_EQ(f.run("D01").state, RuleState::NotEvaluable);
    EXPECT_EQ(f.run("D02").state, RuleState::NotEvaluable);
}

TEST(Rules, D03HotThreadNeedsDetailAndNeverNamesAMainThread) {
    auto f = cpuBound();
    EXPECT_EQ(f.run("D03").state, RuleState::NotEvaluable);
    f.session.detailedThreads = true;
    f.each([](WindowFeatures& w) { w.busiestThreadCores = 0.97; });
    const auto r = f.run("D03");
    EXPECT_EQ(r.state, RuleState::Triggered);
    for (const auto& text : {r.plain, r.technical, r.title, r.retest, r.mitigation})
        EXPECT_EQ(text.find("main thread"), std::string::npos) << text;
    f.each([](WindowFeatures& w) { w.busiestThreadCores = 0.4; });
    EXPECT_EQ(f.run("D03").state, RuleState::NotTriggered);
}

TEST(Rules, D04NeedsSustainedPressureDuringSlowPeriods) {
    Fixture f;
    f.each([](WindowFeatures& w) { w.availableRamRatio = 0.06; w.commitRatio = 0.5; });
    EXPECT_EQ(f.run("D04").state, RuleState::NotTriggered) << "pressure without slow periods";
    f.each([](WindowFeatures& w) { w.slow = true; });
    EXPECT_EQ(f.run("D04").confidence, Confidence::Possible);
    f.each([](WindowFeatures& w) { w.hardFaults = 40; });
    EXPECT_EQ(f.run("D04").confidence, Confidence::Likely);
}

// Counterexample: aggregate video memory never becomes "pressure".
TEST(Rules, D05ReportsHeadroomOnly) {
    Fixture f;
    f.session.deviceVramCapacityBytes = 8e9;
    f.each([](WindowFeatures& w) { w.deviceVramBytes = 7.9e9; });
    const auto r = f.run("D05");
    EXPECT_EQ(r.classification, "low_vram_headroom");
    EXPECT_EQ(r.confidence, Confidence::Observed);
    EXPECT_EQ(r.severity, Severity::Info);
    EXPECT_EQ(r.classification.find("pressure"), std::string::npos);
    f.each([](WindowFeatures& w) { w.deviceVramBytes = 3e9; });
    EXPECT_EQ(f.run("D05").state, RuleState::NotTriggered);
    f.session.deviceVramCapacityBytes.reset();
    EXPECT_EQ(f.run("D05").state, RuleState::NotEvaluable);
}

TEST(Rules, D06BaselineIsInconclusiveAndDetailedNeedsRepetition) {
    Fixture f;
    f.hitches = {Fixture::hitch(5), Fixture::hitch(20), Fixture::hitch(35)};
    auto r = f.run("D06");
    EXPECT_EQ(r.confidence, Confidence::Inconclusive);
    EXPECT_EQ(r.classification, "storage_stall_unconfirmed");
    f.session.detailedIo = true;
    EXPECT_EQ(f.run("D06").state, RuleState::NotTriggered);
    f.hitches[0].ioLatencyMs = 25;
    EXPECT_EQ(f.run("D06").state, RuleState::NotTriggered) << "one coincidence is not repetition";
    f.hitches[1].ioReadBytes = 16.0 * 1024 * 1024;
    r = f.run("D06");
    EXPECT_EQ(r.classification, "storage_stall");
    EXPECT_EQ(r.confidence, Confidence::Possible);
}

TEST(Rules, D07GpuIdleDuringRepeatedHitches) {
    Fixture f;
    f.hitches = {Fixture::hitch(5), Fixture::hitch(20)};
    EXPECT_EQ(f.run("D07").state, RuleState::NotEvaluable) << "no GPU busy or wait data around the hitches";
    for (auto& h : f.hitches) h.gpuBusyRatio = 0.05;
    EXPECT_EQ(f.run("D07").classification, "wait_stall");
    for (auto& h : f.hitches) h.gpuBusyRatio = 0.9;
    EXPECT_EQ(f.run("D07").state, RuleState::NotTriggered);
}

TEST(Rules, D08NeedsMeasuredCachesAndNeverExceedsPossible) {
    Fixture f;
    EXPECT_EQ(f.run("D08").state, RuleState::NotEvaluable) << "the caches were not measured";
    f.hitches = {Fixture::hitch(5), Fixture::hitch(20)};
    f.session.shaderCacheBytesGrown = 0.0;
    EXPECT_EQ(f.run("D08").state, RuleState::NotTriggered);
    // Small writes right around repeated hitches count even when the caches grew little.
    f.session.gameCacheWriteBytes = 4096.0;
    f.hitches[0].cacheWriteBytes = 2048.0;
    EXPECT_EQ(f.run("D08").state, RuleState::NotTriggered) << "one coincidence is not repetition";
    f.hitches[1].cacheWriteBytes = 2048.0;
    const auto r = f.run("D08");
    EXPECT_EQ(r.state, RuleState::Triggered);
    EXPECT_EQ(r.confidence, Confidence::Possible);
}

TEST(Rules, D05UsesPagingOnlyWhenItWasMeasured) {
    Fixture f;
    f.session.deviceVramCapacityBytes = 8e9;
    f.each([](WindowFeatures& w) { w.deviceVramBytes = 7.9e9; });
    const auto without = f.run("D05");
    f.session.pagedBytesTotal = 0.0;
    const auto with = f.run("D05");
    ASSERT_EQ(with.evidence.size(), without.evidence.size() + 1);
    EXPECT_FALSE(with.evidence.back().supporting) << "nothing was moved";
    EXPECT_EQ(with.confidence, Confidence::Observed);
}

TEST(Rules, DetailedTraceContextAddsEvidenceWithoutRaisingConfidence) {
    Fixture f;
    f.session.detailedIo = true;
    f.hitches = {Fixture::hitch(5), Fixture::hitch(20)};
    for (auto& h : f.hitches) {
        h.ioReadBytes = 16.0 * 1024 * 1024;
        h.gpuBusyRatio = 0.05;
    }
    f.session.gameDataReadShare = 0.1;
    f.session.topWakePair = "main -> worker (60% of wake-ups)";
    const auto storage = f.run("D06");
    EXPECT_EQ(storage.confidence, Confidence::Possible);
    EXPECT_TRUE(std::any_of(storage.evidence.begin(), storage.evidence.end(),
                            [](const RuleEvidence& e) { return e.metric == "game_folder_read_share" && !e.supporting; }));
    const auto wait = f.run("D07");
    EXPECT_EQ(wait.confidence, Confidence::Possible);
    EXPECT_NE(wait.technical.find("main -> worker"), std::string::npos);
}

TEST(Rules, D09CountsMemoryRequestsWhenTheyWereTraced) {
    Fixture f;
    f.each([](WindowFeatures& w) { w.privateBytes = 2e9 + w.index * 2e8; });
    f.session.allocationsPerSecond = 1200.0;
    const auto r = f.run("D09");
    EXPECT_EQ(r.confidence, Confidence::Possible);
    EXPECT_TRUE(std::any_of(r.evidence.begin(), r.evidence.end(),
                            [](const RuleEvidence& e) { return e.metric == "memory_requests_per_second"; }));
}

TEST(Rules, D15NeedsTheLibraryListAndOnlyReportsWhatWasLoaded) {
    Fixture f;
    EXPECT_EQ(f.run("D15").state, RuleState::NotEvaluable);
    f.session.modulesSeen = true;
    EXPECT_EQ(f.run("D15").state, RuleState::NotTriggered);
    f.session.overlayModules = {"gameoverlayrenderer64.dll"};
    const auto r = f.run("D15");
    EXPECT_EQ(r.state, RuleState::Triggered);
    EXPECT_EQ(r.severity, Severity::Info);
}

TEST(Rules, D09SteadyGrowthOnlyAndNeverALeak) {
    Fixture f;
    f.each([](WindowFeatures& w) { w.privateBytes = 2e9 + w.index * 2e8; });
    const auto r = f.run("D09");
    EXPECT_EQ(r.classification, "memory_growth");
    EXPECT_EQ(r.confidence, Confidence::Possible);
    EXPECT_EQ(r.plain.find("leak"), std::string::npos);
    f.each([](WindowFeatures& w) { w.privateBytes = 2e9 + std::min<std::int64_t>(w.index, 4) * 4e8; });   // levels off
    EXPECT_EQ(f.run("D09").state, RuleState::NotTriggered);
    f.session.activeSeconds = 20;
    EXPECT_EQ(f.run("D09").state, RuleState::NotEvaluable);
}

TEST(Rules, D10NeedsReasonsLowerClocksAndSlowerFrames) {
    Fixture f;
    f.each([](WindowFeatures& w) { w.throttleShare = 0.0; w.graphicsClockMhz = 2800; });
    for (int i = 5; i < 10; ++i) {
        f.windows[static_cast<std::size_t>(i)].throttleShare = 1.0;
        f.windows[static_cast<std::size_t>(i)].graphicsClockMhz = 2000;
        f.windows[static_cast<std::size_t>(i)].medianMs = 24;
        f.windows[static_cast<std::size_t>(i)].hotShare = 1.0;
    }
    EXPECT_EQ(f.run("D10").confidence, Confidence::Likely);
    for (int i = 5; i < 10; ++i) f.windows[static_cast<std::size_t>(i)].medianMs = 16.7;
    EXPECT_EQ(f.run("D10").state, RuleState::NotTriggered) << "reasons without slower frames";
    f.each([](WindowFeatures& w) { w.throttleShare.reset(); });
    EXPECT_EQ(f.run("D10").state, RuleState::NotEvaluable);
}

TEST(Rules, D10APowerLimitAloneIsNotAWarningAndMenusAreNotTheComparison) {
    Fixture f;
    // Gameplay at the card's power limit throughout; the only windows without a reason are an idle, faster menu.
    f.each([](WindowFeatures& w) { w.throttleShare = 1.0; w.hotShare = 0.0; w.graphicsClockMhz = 2600; w.gpuUtilPercent = 95; w.medianMs = 7; });
    for (int i = 0; i < 5; ++i) {
        auto& menu = f.windows[static_cast<std::size_t>(i)];
        menu.throttleShare = 0.0;
        menu.graphicsClockMhz = 2900;
        menu.gpuUtilPercent = 20;
        menu.medianMs = 4;
    }
    const auto quiet = f.run("D10");
    EXPECT_EQ(quiet.state, RuleState::NotTriggered);
    EXPECT_NE(quiet.reason.find("power limit"), std::string::npos);

    // Some busy windows without the limit, faster and at a higher clock: told, but as information about a heavy scene.
    for (int i = 0; i < 5; ++i) {
        auto& light = f.windows[static_cast<std::size_t>(i)];
        light.gpuUtilPercent = 95;
        light.graphicsClockMhz = 2850;
        light.medianMs = 6;
    }
    const auto r = f.run("D10");
    EXPECT_EQ(r.classification, "power_limit");
    EXPECT_EQ(r.severity, Severity::Info);
    EXPECT_EQ(r.mitigation.find("airflow"), std::string::npos);
}

// A constant processor workload paces frames as evenly as a limiter: at an unusual rate a full core explains it.
TEST(Rules, EvenFramesAtAnUnusualRateWithAFullCoreAreNotACap) {
    auto f = cpuBound();
    f.each([](WindowFeatures& w) { w.pacingShare = 0.97; w.pacingRateFps = 43.4; w.busiestThreadCores = 0.98; });
    EXPECT_EQ(f.run("D11").state, RuleState::NotTriggered);
    EXPECT_EQ(f.run("D02").state, RuleState::Triggered);
    f.each([](WindowFeatures& w) { w.busiestThreadCores = 0.2; });
    EXPECT_EQ(f.run("D11").state, RuleState::Triggered);
}

TEST(Rules, D11NegativeForUnevenFrames) {
    auto f = gpuBound();
    f.each([](WindowFeatures& w) { w.pacingShare = 0.4; w.pacingRateFps = 60; });
    EXPECT_EQ(f.run("D11").state, RuleState::NotTriggered);
}

TEST(Rules, D12FromCpuLoadOrLostFrames) {
    Fixture f;
    f.each([](WindowFeatures& w) { w.otherCpuPercent = 10; });
    EXPECT_EQ(f.run("D12").state, RuleState::NotTriggered);
    f.session.lossShare = 0.05;
    EXPECT_EQ(f.run("D12").state, RuleState::Triggered);
    f.session.lossShare.reset();
    f.each([](WindowFeatures& w) { w.otherCpuPercent = 70; });
    EXPECT_EQ(f.run("D12").classification, "interference");
}

TEST(Rules, MixedSessionAndNoRuleEverSaysNoBottleneck) {
    auto f = gpuBound();
    for (int i = 5; i < 10; ++i) {
        auto& w = f.windows[static_cast<std::size_t>(i)];
        w.gpuBusyRatio = 0.4;
        w.cpuBusyRatio = 0.97;
    }
    EXPECT_EQ(sessionClass(f.windows, f.config), "mixed");
    for (const auto& r : evaluateRules(RuleInputs{f.windows, f.hitches, f.session, f.config}))
        EXPECT_EQ((r.plain + r.technical).find("no bottleneck"), std::string::npos) << r.ruleId;
}

}  // namespace
}  // namespace ludoris::analysis
