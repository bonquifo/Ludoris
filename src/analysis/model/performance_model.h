#pragma once
// GAME_SUMMARY_PLAN WP2: what one recording says about the time each part spends on a frame. One entry per evaluable
// 5-second stretch, plus a histogram of the rendered frame times and how the slowest 1 % of frames split between the
// graphics card and the processor. Stored with the recording, so the game page never reads millions of frames again.
// Pure: everything comes from the arguments. A figure that was not measured is absent.
#include "../rules/rules.h"
#include "../windows/window_features.h"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace ludoris::analysis {

inline constexpr const char* kModelVersion = "model/1.1.0";
inline constexpr const char* kModelSelector = "model";   // the summaries row that holds it

struct Stretch {
    double seconds = 0;
    double frameMs = 0;                          // median rendered frame time
    double presentMs = 0;                        // median of all presents, generated ones included
    std::optional<double> gpuMs, cpuMs;          // median busy time per rendered frame
    std::optional<double> threadCores;           // busiest thread, in cores
    std::optional<double> shownFps;              // frames that reached the screen
    std::optional<double> gpuClockMhz, gpuUtil;
    Limit limit = Limit::None;
    std::optional<double> capRate;               // the rate a capped stretch holds
};

struct PerformanceModel {
    std::vector<Stretch> stretches;
    std::vector<std::int64_t> histogram;         // rendered frame times below 100 ms, 0.25 ms bins
    std::int64_t overflowCount = 0;              // rendered frames of 100 ms or longer
    double overflowMs = 0;
    std::int64_t frames = 0;                     // rendered frames
    double seconds = 0;
    std::int64_t presents = 0;
    std::int64_t slowFrames = 0, slowGpu = 0, slowCpu = 0;   // the slowest 1 % of rendered frames, by what was busy

    bool empty() const { return frames == 0; }
};

// `configuredCap` is the frame cap (or refresh rate under VSync) the recording's conditions state.
PerformanceModel buildModel(const std::vector<WindowFeatures>& windows, const std::vector<Present>& rendered, std::int64_t presents,
                            std::optional<double> configuredCap, const RulesConfig& config);

nlohmann::json toJson(const PerformanceModel& model);
// Empty when the document is not a model of this version.
std::optional<PerformanceModel> modelFromJson(const nlohmann::json& j);

const char* limitName(Limit limit);

}  // namespace ludoris::analysis
