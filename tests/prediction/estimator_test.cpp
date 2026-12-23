// predict/1.0.0 over SYNTHETIC run descriptors. The numbers demonstrate arithmetic and rules only; none is a measurement.
#include "analysis/predict/estimator.h"

#include <gtest/gtest.h>

#include <algorithm>

namespace ludoris::analysis::predict {
namespace {

FieldMap setup() {
    return {{field::kBuild, "build-1"},      {field::kRoute, "bench"},       {field::kResolution, "2560x1440"},
            {field::kRenderScale, "1"},      {field::kQualityPreset, "high"}, {field::kUpscaler, "native"},
            {field::kFrameGeneration, "off"}, {field::kRayTracing, "off"},   {field::kFrameCap, "uncapped"},
            {field::kVsync, "off"},          {field::kWarmup, "warmup 0 s, segment none"},
            {field::kCollector, "baseline, sensors every 1000 ms"},          {field::kGpu, "10de:0001 subsystem 00000001"},
            {field::kGpuVram, "16 GiB"},     {field::kFormFactor, "desktop"}, {field::kCpu, "cpu a (1/2/3, 8c 16t)"},
            {field::kRamCapacity, "32 GiB"}, {field::kRamSpeed, "6000 MT/s"}, {field::kStorageClass, "nvme"},
            {field::kGpuDriver, "1.0"},      {field::kOsBuild, "10.0.1"}};
}

RunDescriptor run(const std::string& id, double avg, const FieldMap& fields, std::int64_t start, bool imported = false) {
    RunDescriptor r;
    r.sessionId = id;
    r.gameId = "game";
    r.imported = imported;
    r.startUtc = start;
    r.completeness = "complete";
    r.fields = fields;
    RunMetrics m;
    m.avgFps = avg;
    m.onePercentLowFps = avg * 0.7;
    m.eligibleFrames = 3000;
    m.activeSeconds = 60.0;
    m.coverage = 1.0;
    r.metrics[FrameDomain::AppFrame] = m;
    return r;
}

FieldMap with(FieldMap m, const std::string& key, const std::string& value) {
    m[key] = value;
    return m;
}

EstimateRequest request(const FieldMap& target, const std::string& baseline = "", Method method = Method::Auto) {
    EstimateRequest r;
    r.gameId = "game";
    r.target = target;
    if (!baseline.empty()) r.baselineSessionId = baseline;
    r.method = method;
    return r;
}

// Baseline runs a0..a2 at scale 1.0 with [50, 52, 54] and pairs whose ratios are given; candidate runs live on other
// hardware (another CPU), so the target itself (scale 0.5 on today's CPU) has never been measured.
std::vector<RunDescriptor> scalingRuns(const std::vector<std::pair<double, double>>& pairs) {
    std::vector<RunDescriptor> out;
    const double base[] = {50, 52, 54};
    for (int i = 0; i < 3; ++i) out.push_back(run("a" + std::to_string(i), base[i], setup(), 10 + i));
    const FieldMap elsewhere = with(setup(), field::kCpu, "cpu b (1/2/3, 8c 16t)");
    for (std::size_t i = 0; i < pairs.size(); ++i) {
        out.push_back(run("pa" + std::to_string(i), pairs[i].first, elsewhere, 100 + static_cast<std::int64_t>(i) * 10));
        out.push_back(run("pb" + std::to_string(i), pairs[i].second, with(elsewhere, field::kRenderScale, "0.5"),
                          101 + static_cast<std::int64_t>(i) * 10));
    }
    return out;
}

const std::vector<std::pair<double, double>> kGoodPairs = {{100, 120}, {100, 125}, {100, 130}, {100, 126}};

TEST(Estimator, TheSpecificationFixtureScalesTheBaselineMedianByTheTrainingMedian) {
    const auto target = with(setup(), field::kRenderScale, "0.5");
    const auto e = computeEstimate(request(target, "a1"), scalingRuns(kGoodPairs));
    ASSERT_EQ(e["status"], "estimated") << e.dump(1);
    EXPECT_EQ(e["method"], "paired_scaling");
    const auto& avg = e["avgFps"];
    EXPECT_DOUBLE_EQ(avg["median"].get<double>(), 65.0);
    EXPECT_DOUBLE_EQ(avg["beforeWidening"]["low"].get<double>(), 60.0);
    EXPECT_NEAR(avg["beforeWidening"]["high"].get<double>(), 70.2, 1e-9);
    // Held-out pair: predicted 125, observed 126.
    const double worst = 1.0 / 126.0;
    EXPECT_NEAR(avg["holdout"]["worstError"].get<double>(), worst, 1e-12);
    EXPECT_NEAR(avg["low"].get<double>(), 60.0 * (1 - worst), 1e-9);
    EXPECT_NEAR(avg["high"].get<double>(), 70.2 * (1 + worst), 1e-9);
    EXPECT_EQ(avg["holdout"]["n"], 1);
    EXPECT_FALSE(e["onePercentLowFps"].is_null());
    EXPECT_EQ(e["transition"]["component"], "render scale");
    int train = 0, holdout = 0, baseline = 0;
    for (const auto& s : e["sources"]) {
        const std::string role = s["role"];
        train += role.rfind("train", 0) == 0;
        holdout += role.rfind("holdout", 0) == 0;
        baseline += role == "baseline";
    }
    EXPECT_EQ(train, 6);
    EXPECT_EQ(holdout, 2);
    EXPECT_EQ(baseline, 3);
}

TEST(Estimator, IsDeterministicAndIndependentOfTheOrderTheRunsArrive) {
    const auto req = request(with(setup(), field::kRenderScale, "0.5"), "a1");
    auto runs = scalingRuns(kGoodPairs);
    const auto first = computeEstimate(req, runs);
    EXPECT_EQ(first.dump(), computeEstimate(req, runs).dump());
    std::reverse(runs.begin(), runs.end());
    EXPECT_EQ(computeEstimate(req, runs)["avgFps"], first["avgFps"]);
}

TEST(Estimator, AFailedHoldoutWithholdsTheNumber) {
    const auto e = computeEstimate(request(with(setup(), field::kRenderScale, "0.5"), "a1"),
                                   scalingRuns({{100, 120}, {100, 125}, {100, 130}, {100, 180}}));
    EXPECT_EQ(e["status"], "insufficient_evidence");
    EXPECT_TRUE(e["avgFps"].is_null());
    EXPECT_NE(e["reasons"].dump().find("validation failed"), std::string::npos);
}

TEST(Estimator, TooFewPairsListsWhatIsMissing) {
    const auto e = computeEstimate(request(with(setup(), field::kRenderScale, "0.5"), "a1"), scalingRuns({{100, 120}, {100, 125}}));
    EXPECT_EQ(e["status"], "insufficient_evidence");
    EXPECT_NE(e["missingEvidence"].dump().find("2 more pair"), std::string::npos) << e["missingEvidence"].dump();
}

TEST(Estimator, ColdStartSaysWhatToRecordAndGivesNoNumber) {
    const auto e = computeEstimate(request(setup()), {});
    EXPECT_EQ(e["status"], "insufficient_evidence");
    EXPECT_TRUE(e["avgFps"].is_null());
    EXPECT_TRUE(e["onePercentLowFps"].is_null());
    EXPECT_FALSE(e["missingEvidence"].empty());
}

TEST(Estimator, OneOrTwoExactRunsArePointsNotARange) {
    const auto e = computeEstimate(request(setup()), {run("a", 100, setup(), 1), run("b", 110, setup(), 2)});
    EXPECT_EQ(e["status"], "measured_reference");
    EXPECT_EQ(e["method"], "exact_runs");
    EXPECT_EQ(e["avgFps"]["points"].size(), 2u);
    EXPECT_TRUE(e["avgFps"]["median"].is_null());
}

TEST(Estimator, ThreeRunsGiveAMedianAndRangeAndTenGivePercentiles) {
    std::vector<RunDescriptor> runs;
    for (int i = 0; i < 3; ++i) runs.push_back(run("r" + std::to_string(i), 100 + 5 * i, setup(), i));
    auto req = request(setup());
    req.targetFps = 100.0;
    auto e = computeEstimate(req, runs);
    EXPECT_EQ(e["method"], "matched_range");
    EXPECT_EQ(e["intervalType"], "observed_min_max");
    EXPECT_DOUBLE_EQ(e["avgFps"]["median"].get<double>(), 105);
    EXPECT_DOUBLE_EQ(e["avgFps"]["low"].get<double>(), 100);
    EXPECT_DOUBLE_EQ(e["avgFps"]["high"].get<double>(), 110);
    EXPECT_EQ(e["avgFps"]["meetsTarget"], "meets_historically");
    EXPECT_EQ(e["onePercentLowFps"]["meetsTarget"], "below_target") << "the 1% low is judged on its own";
    req.targetFps = 105.0;
    EXPECT_EQ(computeEstimate(req, runs)["avgFps"]["meetsTarget"], "uncertain");
    for (int i = 3; i < 10; ++i) runs.push_back(run("r" + std::to_string(i), 100 + i, setup(), i));
    e = computeEstimate(request(setup()), runs);
    EXPECT_EQ(e["intervalType"], "empirical_p10_p90");
    EXPECT_FALSE(e["avgFps"]["p10"].is_null());
}

TEST(Estimator, ShortPartialOrLossyRunsAreExcludedWithAReason) {
    auto shortRun = run("short", 100, setup(), 1);
    shortRun.metrics[FrameDomain::AppFrame].activeSeconds = 3.0;
    auto partial = run("partial", 100, setup(), 2);
    partial.completeness = "partial";
    auto lossy = run("lossy", 100, setup(), 3);
    lossy.lossShare = 0.05;
    const auto e = computeEstimate(request(setup()), {shortRun, partial, lossy});
    EXPECT_EQ(e["excluded"].size(), 3u);
    EXPECT_EQ(e["status"], "insufficient_evidence");
}

TEST(Estimator, AnotherBuildOrAVariantIsAMismatchNotAMatch) {
    std::vector<RunDescriptor> runs;
    for (int i = 0; i < 3; ++i) runs.push_back(run("r" + std::to_string(i), 100, setup(), i));
    for (const auto& [key, value] : std::vector<std::pair<std::string, std::string>>{
             {field::kBuild, "build-2"}, {field::kGpuVram, "8 GiB"}, {field::kFormFactor, "laptop"}}) {
        const auto e = computeEstimate(request(with(setup(), key, value)), runs);
        EXPECT_EQ(e["status"], "mismatch") << key;
        EXPECT_TRUE(e["avgFps"].is_null()) << key;
        EXPECT_FALSE(e["nearest"].empty()) << key;
    }
}

TEST(Estimator, PresetUpscalerAndFrameGenerationDifferencesNeverMatch) {
    std::vector<RunDescriptor> runs;
    for (int i = 0; i < 3; ++i) runs.push_back(run("r" + std::to_string(i), 100, setup(), i));
    for (const auto& [key, value] : std::vector<std::pair<std::string, std::string>>{
             {field::kQualityPreset, "medium"}, {field::kUpscaler, "dlss_quality"}, {field::kFrameGeneration, "on"}}) {
        const auto e = computeEstimate(request(with(setup(), key, value)), runs);
        EXPECT_EQ(e["status"], "insufficient_evidence") << key;
        EXPECT_TRUE(e["avgFps"].is_null()) << key;
    }
}

TEST(Estimator, AnUnknownCoreConditionNeverMatches) {
    auto target = setup();
    target.erase(field::kQualityPreset);
    std::vector<RunDescriptor> runs;
    for (int i = 0; i < 3; ++i) runs.push_back(run("r" + std::to_string(i), 100, target, i));
    const auto e = computeEstimate(request(target), runs);
    EXPECT_EQ(e["status"], "insufficient_evidence");
    EXPECT_NE(e["missingEvidence"].dump().find("quality_preset"), std::string::npos);
}

TEST(Estimator, ChangingTwoThingsIsRefused) {
    const auto target = with(with(setup(), field::kRenderScale, "0.5"), field::kGpu, "10de:0002 subsystem 00000001");
    const auto e = computeEstimate(request(target, "a1"), scalingRuns(kGoodPairs));
    EXPECT_EQ(e["status"], "insufficient_evidence");
    EXPECT_NE(e["reasons"].dump().find("more than one thing changes"), std::string::npos) << e["reasons"].dump();
}

TEST(Estimator, CappedBaselinesAreNotScaled) {
    auto runs = scalingRuns(kGoodPairs);
    for (auto& r : runs) r.fields[field::kFrameCap] = "capped 60";
    const auto e = computeEstimate(request(with(with(setup(), field::kFrameCap, "capped 60"), field::kRenderScale, "0.5"), "a1"), runs);
    EXPECT_EQ(e["status"], "insufficient_evidence");
    EXPECT_NE(e["reasons"].dump().find("frame cap"), std::string::npos) << e["reasons"].dump();
}

TEST(Estimator, AnUnstableBaselineIsRefused) {
    auto runs = scalingRuns(kGoodPairs);
    runs[2].metrics[FrameDomain::AppFrame].avgFps = 90.0;
    const auto e = computeEstimate(request(with(setup(), field::kRenderScale, "0.5"), "a1"), runs);
    EXPECT_EQ(e["status"], "insufficient_evidence");
    EXPECT_NE(e["reasons"].dump().find("unstable"), std::string::npos);
}

TEST(Estimator, ImportedRunsAreCountedAndLabelled) {
    std::vector<RunDescriptor> runs;
    for (int i = 0; i < 3; ++i) runs.push_back(run("r" + std::to_string(i), 100, setup(), i, i > 0));
    const auto e = computeEstimate(request(setup()), runs);
    EXPECT_EQ(e["localRuns"], 1);
    EXPECT_EQ(e["importedRuns"], 2);
    EXPECT_NE(e["caveats"].dump().find("unverified"), std::string::npos);
}

TEST(Estimator, ACandidateCardNobodyMeasuredGetsNoNumberAndNoPercentage) {
    std::vector<RunDescriptor> runs;
    for (int i = 0; i < 3; ++i) runs.push_back(run("r" + std::to_string(i), 100, setup(), i));
    auto target = with(setup(), field::kGpu, "rtx 5080");
    target.erase(field::kGpuVram);
    const auto e = computeEstimate(request(target, "r0"), runs);
    EXPECT_EQ(e["status"], "insufficient_evidence");
    EXPECT_TRUE(e["avgFps"].is_null());
    EXPECT_FALSE(e["nearest"].empty());
    EXPECT_FALSE(e["missingEvidence"].empty());
}

TEST(Estimator, TheSameSessionIsNeverCountedTwice) {
    const auto one = run("same", 100, setup(), 1);
    const auto e = computeEstimate(request(setup()), {one, one, one});
    EXPECT_EQ(e["independentRuns"], 1);
}

TEST(Estimator, TheRequestSurvivesAJsonRoundTrip) {
    auto req = request(setup(), "a1", Method::PairedScaling);
    req.targetFps = 144.0;
    const auto again = estimateRequestFrom(nlohmann::json(req));
    ASSERT_TRUE(again.ok());
    EXPECT_EQ(nlohmann::json(again.value()), nlohmann::json(req));
}

}  // namespace
}  // namespace ludoris::analysis::predict
