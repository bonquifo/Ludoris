#pragma once
// B5.4: the deterministic estimator, predict/1.0.0 (PREDICTION_ENGINE.md). Pure: the same request and the same runs give
// the same result. It reports what was measured, scales only across one measured change that passes held-out
// validation, and otherwise says which evidence is missing. It never derives a frame rate from hardware specifications.
#include "../compare/run_descriptor.h"

#include <nlohmann/json.hpp>

#include <optional>
#include <string>
#include <vector>

namespace ludoris::analysis::predict {

inline constexpr const char* kPredictVersion = "predict/1.0.0";
inline constexpr const char* kPredictConfigVersion = "predict_config/1.0";
inline constexpr const char* kEstimateSchema = "ludoris.estimate/1.0";

// Starting thresholds, to be tuned on real data; every result records them.
struct PredictConfig {
    int minRunsForRange = 3;
    int minRunsForPercentiles = 10;
    int minBaselineRuns = 3;
    int minTrainingPairs = 3;
    int minHoldoutPairs = 1;
    double maxMedianHoldoutError = 0.10;
    double maxHoldoutError = 0.20;
    double maxBaselineSpread = 0.15;          // (max - min) / median of the baseline average FPS
    std::int64_t minEligibleFrames = 100;
    double minActiveSeconds = 10.0;
    double minCoverage = 0.8;
    double maxLossShare = 0.01;
};
nlohmann::json predictConfigDocument(const PredictConfig& c);

enum class Method { Auto, Observed, PairedScaling };

struct EstimateRequest {
    std::string gameId;
    FieldMap target;                              // conditions and candidate hardware
    std::optional<std::string> baselineSessionId; // a local run of today's setup; needed for scaling
    std::optional<double> targetFps;
    Method method = Method::Auto;
};
void to_json(nlohmann::json& j, const EstimateRequest& r);
Result<EstimateRequest> estimateRequestFrom(const nlohmann::json& j);

// `runs` are the finished runs of the game, oldest first.
nlohmann::json computeEstimate(const EstimateRequest& request, const std::vector<RunDescriptor>& runs,
                               const PredictConfig& config = {});

}  // namespace ludoris::analysis::predict
