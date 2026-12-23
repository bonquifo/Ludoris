#pragma once
// B5.4: builds the estimate request from the player's configuration and conditions, runs predict/1.0.0 over the stored
// runs of the game, stores the result with the runs it used, and reproduces a stored estimate from those runs.
#include "../../domain/conditions.h"
#include "../../domain/result.h"
#include "../../storage/store.h"
#include "estimator.h"

#include <nlohmann/json.hpp>

#include <optional>
#include <string>

namespace ludoris::analysis::predict {

class PredictionService {
public:
    explicit PredictionService(storage::Store& store, PredictConfig config = {}) : store_(store), config_(config) {}

    // `config` is {"game": id, "baselineSession"?: id, "method"?: auto|observed|paired_scaling,
    //              "hardware"?: {"fromSession"?: id, "gpu"?: text, "cpu"?: text, ...}}.
    Result<nlohmann::json> estimate(const nlohmann::json& config, const TestConditions& conditions,
                                    std::optional<double> targetFps = std::nullopt);
    Result<nlohmann::json> get(const std::string& estimateId);
    // Recomputes a stored estimate from its stored sources and reports whether the numbers are identical.
    Result<nlohmann::json> reproduce(const std::string& estimateId);

private:
    storage::Store& store_;
    PredictConfig config_;
};

}  // namespace ludoris::analysis::predict
