#pragma once
// ludoris.rules_config/1.0: every threshold of the D01-D15 rules (MASTER_PLAN B4.6, DIAGNOSTICS.md). The values are
// initial engineering heuristics, not universal thresholds. The configuration is stored with each analysis and its hash
// with each finding.
#include <nlohmann/json.hpp>

#include <cstdint>
#include <string>

namespace ludoris::analysis {

inline constexpr const char* kRulesSchema = "ludoris.rules_config/1.0";
inline constexpr const char* kRulesVersion = "rules/1.2.0";

struct RulesConfig {
    // windows
    double windowSeconds = 5.0;
    std::int64_t minWindowFrames = 60;
    double minWindowCoverage = 0.90;
    double slowWindowFactor = 1.10;          // window median frame time above this multiple of the session median is slow
    double sessionAgreement = 0.60;          // share of evaluable windows needed for a whole-session class
    std::int64_t minRuleWindows = 2;         // a windowed rule needs at least this many supporting windows ...
    double minRuleShare = 0.20;              // ... and this share of the windows it could be evaluated in
    // D01 / D02
    double gpuBusyRatioHigh = 0.85;
    double gpuUtilHighPercent = 90.0;
    double gpuBusyRatioLow = 0.65;
    double cpuBusyRatioHigh = 0.85;
    double hotThreadCores = 0.85;            // D02 corroboration
    // D03
    double hotThreadCoresD03 = 0.90;
    // D04
    double availableRatioLow = 0.10;
    double commitRatioHigh = 0.90;
    // D05
    double vramHeadroomRatio = 0.90;
    // D06
    double diskLatencySlowMs = 10.0;
    double hitchIoBytes = 4.0 * 1024 * 1024;
    std::int64_t minRepeatedHitches = 2;
    // D07
    double gpuCollapseRatio = 0.25;
    double gpuNormalRatio = 0.50;
    // D09
    double minSessionSecondsRetention = 60.0;
    double retentionMinBytes = 256.0 * 1024 * 1024;
    double retentionMinGrowthRatio = 0.10;
    double retentionPlateauRatio = 0.25;     // the last phase step must be at least this share of the mean step
    // D10
    double clockDropRatio = 0.95;
    double throttleSlowdown = 1.05;
    double throttleBusyUtilPercent = 80.0;   // only stretches this busy are compared: menus and loading run faster
    // D11
    double capTolerance = 0.03;
    double capClusterShare = 0.70;
    double pacingClusterShare = 0.90;        // unconfigured cap: stricter clustering at a common rate
    double capGpuHeadroomRatio = 0.90;
    double pacingGpuHeadroomRatio = 0.80;
    // D12
    double otherGpuPercent = 20.0;
    double otherCpuPercent = 50.0;
    double lossShare = 0.01;
    // D13
    double shownRatioLow = 0.75;             // frames shown below this share of frames drawn
    // D14
    double declineRatio = 0.15;              // average frame time rise from the first to the last phase
    double minDeclineSeconds = 60.0;
    // D08
    double shaderCacheGrowthBytes = 1.0 * 1024 * 1024;
};

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(RulesConfig, windowSeconds, minWindowFrames, minWindowCoverage,
    slowWindowFactor, sessionAgreement, minRuleWindows, minRuleShare, gpuBusyRatioHigh, gpuUtilHighPercent,
    gpuBusyRatioLow, cpuBusyRatioHigh, hotThreadCores, hotThreadCoresD03, availableRatioLow, commitRatioHigh,
    vramHeadroomRatio, diskLatencySlowMs, hitchIoBytes, minRepeatedHitches, gpuCollapseRatio, gpuNormalRatio,
    minSessionSecondsRetention, retentionMinBytes, retentionMinGrowthRatio, retentionPlateauRatio, clockDropRatio,
    throttleSlowdown, throttleBusyUtilPercent, capTolerance, capClusterShare, pacingClusterShare, capGpuHeadroomRatio, pacingGpuHeadroomRatio,
    otherGpuPercent, otherCpuPercent, lossShare, shownRatioLow, declineRatio, minDeclineSeconds, shaderCacheGrowthBytes)

// The stored form: {"schema": ..., "version": ..., "thresholds": {...}}.
nlohmann::json rulesConfigDocument(const RulesConfig& config);

}  // namespace ludoris::analysis
