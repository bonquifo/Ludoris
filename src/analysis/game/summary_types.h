#pragma once
// GAME_SUMMARY_PLAN: the inputs and the result of the game summary. A missing value stays absent, never zero.
#include <optional>
#include <string>
#include <vector>

namespace ludoris::analysis::game {

// What the sensors said in one recording.
struct Telemetry {
    std::optional<double> gpuTempAvg, gpuTempMax;                 // Celsius
    std::optional<double> gpuPowerAvg, gpuPowerMax, gpuPowerLimit;   // watts
    std::optional<double> heldPowerShare, heldHeatShare;          // 0..1 of the samples
    std::optional<double> cpuPowerAvg, cpuPowerMax;               // watts
    std::optional<double> cpuRatedPowerW;                         // from the processor table
    std::optional<double> cpuClockMaxMhz;                         // highest effective clock of a busy core
    std::optional<double> busiestThreadMedian;                    // share of one core
    std::optional<double> vramPeakBytes, vramTotalBytes;
    std::optional<double> gameMemoryLowBytes, gameMemoryHighBytes;
};

// One part compared with what it can do.
struct HardwareCheck {
    enum class State { Ok, Below, Unknown };
    std::string id;                 // "pcie", "memory_speed", ...
    std::string part;               // "gpu" | "cpu" | "memory" | "disk" | "display"
    State state = State::Unknown;
    std::string text;               // "Graphics card link x8 of x16"
    std::string advice;             // what to look at; only when below
    std::string brief;              // "Link x8 of x16", short enough to write on the part; only when below
};

struct PartState {
    enum class Kind { Bottleneck, WeakLink, Below, Watch, Pace };
    std::string part;               // "gpu" | "cpu" | "memory" | "disk" | "display"
    Kind kind = Kind::Pace;
    std::string text;               // the whole statement
    std::string brief;              // a short form for the drawing, when the statement is too long for it
};

struct Goal {
    std::optional<double> fps;
    std::string source;             // measured_cap | game_settings | driver_profile | player | vsync | none
    bool againstShown = false;      // compared with the frames shown rather than rendered
    std::string note;               // why there is no goal although a cap is set
};

struct Shares {
    double gpu = 0, cpu = 0, cap = 0, none = 0;
    double seconds = 0;
};

struct Ceilings {
    std::optional<double> delivered, gpu, cpuLow, cpuHigh, efficiency;
    bool gpuAtLeast = false;        // the card ran below its highest clock under load
};

struct GameSummary {
    bool available = false;         // false when no recording can be modelled
    std::string label = "unknown";  // mostly_gpu | mostly_cpu | mixed | capped | none
    std::string grade;              // smooth | some_hitches | rough
    Shares shares;
    Goal goal;
    std::optional<double> goalHeldShare;
    std::optional<bool> meetsGoal;
    std::optional<double> renderedFps, shownFps, onePercentLowFps, medianFps, steadyFps, hitchesPerHour;
    std::optional<double> stallShare, longestStallMs;   // stall rate (0..1 of recorded time) and the longest stalled frame
    bool frameGeneration = false;
    Ceilings ceilings;
    std::vector<PartState> parts;
    std::vector<HardwareCheck> hardware;

    std::string headline;           // "MOSTLY GPU-BOUND · MEETS YOUR GOAL OF 120 FPS"
    std::string splitLine;          // "Graphics card 80 %  ·  Processor 2 %  ·  No clear limit 18 %"
    std::vector<std::string> explanation;
    std::vector<std::string> howItRuns, canDo, uses, temperature, yourHardware, holdsBack, worksWell, worthTrying, howSure;
};

}  // namespace ludoris::analysis::game
