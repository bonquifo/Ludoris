#pragma once
// B4.5: cuts one frame series into fixed windows and attaches the sensor readings of each window (B4.4), and collects
// what was observed around each hitch. Pure: everything comes from the arguments. A missing signal stays absent.
#include "../metrics/frame_series.h"
#include "../metrics/hitch_detector.h"
#include "../rules/rules.h"
#include "../sensors/sensor_series.h"

#include <map>
#include <optional>
#include <string>
#include <vector>

namespace ludoris::analysis {

struct FrameBusy {
    std::optional<double> cpuBusyMs;
    std::optional<double> gpuBusyMs;
};

// One present, with the processor and graphics time the provider gave it.
struct Present {
    double ms = 0;
    std::optional<double> cpu, gpu;
};
// The frames the game rendered: where frame generation is seen among `presents`, each generated present is added into the
// rendered one that follows it. Without it, the presents as they are. A sum missing one of its parts is absent.
std::vector<Present> renderedFrames(const std::vector<Present>& presents);

struct WindowInputs {
    const FrameSeries& series;
    const std::map<std::int64_t, FrameBusy>& busyBySeq;
    const std::vector<SensorChannel>& channels;
    const std::vector<HitchEvent>& hitches;
    std::string adapterKey;                         // device channels of this adapter
    std::string adapterLuid;                        // engine/process-memory channels of this adapter ("0x...")
    std::optional<double> physicalRamBytes;
    std::optional<double> capFps;
    std::optional<double> targetFps;
    std::optional<SelectionWindow> selection;       // player-selected segment
    const FrameSeries* shown = nullptr;             // the displayed series, when the recording has one
};

// The frame period that the most intervals cluster around, within +/- tolerance.
struct FrameCluster {
    double rateFps = 0;          // the common rate when within 1.5 % of one, else the measured rate
    double share = 0;            // of all intervals
};
std::optional<FrameCluster> dominantCluster(const std::vector<double>& durationsMs, double tolerance);
// `rate` itself, or the common setting it matches (30, 60, 72, 75, 90, 100, 120, 144, 165, 180, 240, 360).
double namedRate(double rate);
// Whether `rate` is one of those common settings.
bool isCommonRate(double rate);

struct WindowResult {
    std::vector<WindowFeatures> windows;
    std::vector<HitchContext> hitches;
    std::vector<Present> rendered;                  // every eligible frame the game rendered, in order
    std::int64_t presents = 0;                      // eligible presents, generated ones included
    std::optional<double> gpuBusyRatioMedian;       // all eligible frames
    double activeSeconds = 0.0;
    bool detailedThreads = false;
    bool detailedIo = false;
};

Result<WindowResult> buildWindows(const WindowInputs& in, const RulesConfig& config);

}  // namespace ludoris::analysis
