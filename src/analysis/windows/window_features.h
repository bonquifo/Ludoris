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
};

struct WindowResult {
    std::vector<WindowFeatures> windows;
    std::vector<HitchContext> hitches;
    std::optional<double> gpuBusyRatioMedian;       // all eligible frames
    double activeSeconds = 0.0;
    bool detailedThreads = false;
    bool detailedIo = false;
};

Result<WindowResult> buildWindows(const WindowInputs& in, const RulesConfig& config);

}  // namespace ludoris::analysis
