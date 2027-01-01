#pragma once
// B4.6 and GAME_INSIGHT_PLAN: the D01-D15 rules (DIAGNOSTICS.md). Each rule is a pure function of per-window features, the session context and
// the configuration. A rule is `not_evaluable` when data it needs is missing (never treated as zero), `not_triggered`
// when the data was there and the conditions did not hold, and `triggered` with evidence otherwise. No rule ever states
// that there is no bottleneck.
#include "../../domain/dto/analysis.h"
#include "rules_config.h"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace ludoris::analysis {

// Features of one analysis window. An absent optional means the data was not collected for that window.
struct WindowFeatures {
    std::int64_t index = 0;
    std::int64_t startNs = 0;
    std::int64_t endNs = 0;
    bool evaluable = false;
    std::string notEvaluableReason;
    std::int64_t frames = 0;
    double coverage = 0.0;
    double medianMs = 0.0;
    std::optional<double> gpuBusyRatio;          // median of gpuBusy / interval on the same frame
    std::optional<double> cpuBusyRatio;          // median of cpuBusy / interval on the same frame
    std::optional<double> configuredCapShare;    // share of intervals within tolerance of the configured cap/refresh period
    std::optional<double> pacingShare;           // share within tolerance of the nearest common frame period
    std::optional<double> pacingRateFps;         // that common rate
    std::optional<double> gpuUtilPercent;        // NVML device utilization (median)
    std::optional<double> otherGpuPercent;       // device utilization minus the game's own 3D+compute engine share
    std::optional<double> processCores;
    std::optional<double> otherCpuPercent;       // system CPU percent minus the game's percent of the system
    std::optional<double> busiestThreadCores;    // detailed trace only
    std::optional<double> availableRamRatio;     // available / physical
    std::optional<double> commitRatio;           // committed / commit limit
    std::optional<double> hardFaults;            // detailed trace only (count in the window)
    std::optional<double> privateBytes;          // process private commit (median)
    std::optional<double> processVramBytes;      // the game's dedicated usage on the adapter
    std::optional<double> deviceVramBytes;       // device-wide used
    std::optional<double> throttleShare;         // share of samples with a thermal/power/hardware slowdown reason
    std::optional<double> hotShare;              // of those, thermal, hardware or power brake (not the normal power limit)
    std::optional<double> graphicsClockMhz;
    std::optional<double> diskLatencyMs;         // system disk average read latency (baseline)
    std::optional<double> drawnFps;              // frames drawn per second in the window
    std::optional<double> shownFps;              // frames that reached the screen per second
    std::optional<double> shownClusterFps;       // the rate the shown intervals cluster around
    std::optional<double> shownClusterShare;
    std::optional<double> pagedBytes;            // GPU memory moved in or out (detailed trace, probe-gated)
    std::optional<double> generatedShare;        // share of presents that were generated frames; absent when none were seen
    std::optional<double> renderedFps;           // frames the game rendered per second, in a window with generated ones
    bool slow = false;
    // For the performance model (GAME_SUMMARY_PLAN): medians over the frames the game rendered, and the window's length.
    double seconds = 0.0;                        // sum of the frame times
    std::optional<double> renderedMedianMs;
    std::optional<double> gpuBusyMs, cpuBusyMs;  // per rendered frame
};

// One hitch with what was observed around it. Absent = that signal was not collected.
struct HitchContext {
    std::int64_t startNs = 0;
    std::int64_t endNs = 0;
    double peakMs = 0.0;
    std::optional<double> gpuBusyRatio;          // median gpuBusy/interval of the hitch frames
    std::optional<double> ioReadBytes;           // detailed: the game's file/disk reads within 100 ms of the hitch
    std::optional<double> ioLatencyMs;           // detailed: disk read latency within 100 ms
    std::optional<double> hardFaults;            // detailed
    std::optional<double> waitMs;                // detailed: ready (waiting for a processor) time within 100 ms
    std::optional<double> cacheWriteBytes;       // detailed: the game's writes into a driver shader cache within 100 ms
};

struct SessionContext {
    std::string sessionId;
    bool hasFrames = false;
    bool detailedThreads = false;                // per-thread scheduling was collected
    bool detailedIo = false;                     // per-process file/disk events were collected
    bool attributionVerified = false;
    CapMode capMode = CapMode::Unknown;
    std::optional<double> capFps;                // configured cap or refresh rate under vsync
    std::optional<double> deviceVramCapacityBytes;
    std::optional<double> lossShare;             // lost / received frames
    double activeSeconds = 0.0;
    std::optional<double> gpuBusyRatioMedian;    // across the whole session
    bool threadsSampled = false;                 // busiest-thread figures come from the 1 Hz sampler, not the kernel trace
    // Frames shown (D13). Absent when the recording has no such data.
    std::optional<double> displayRefreshHz;      // the screen during the recording
    std::string windowModeText;                  // estimate from presentation; empty when unknown
    std::optional<bool> vsyncOn;                 // estimate from the sync interval
    bool frameGenerationOn = false;              // the player says frame generation was on
    bool generatedFramesPresent = false;         // the frame stream marks generated frames
    // Driver shader cache growth during the recording (D08); absent when the caches were not measured.
    std::optional<double> shaderCacheBytesGrown;
    std::optional<std::int64_t> shaderCacheFilesAdded;
    std::optional<double> gameCacheWriteBytes;   // detailed: the game's own writes into a driver shader cache
    // Detailed trace only.
    std::vector<std::string> overlayModules;     // overlay and capture libraries loaded into the game (D15)
    std::optional<double> overlayCpuShare;       // their share of the game's processor samples
    bool modulesSeen = false;                    // library loads were recorded at all
    std::optional<double> pagedBytesTotal;       // GPU paging over the session
    std::optional<double> allocationsPerSecond;  // memory reserve/commit/release requests
    std::optional<std::string> topWakePair;      // "main -> worker 1" with its share
    std::optional<double> gameDataReadShare;     // share of file read bytes that came from the game's folder
};

enum class RuleState { NotEvaluable, NotTriggered, Triggered };
inline const char* ruleStateName(RuleState s) {
    return s == RuleState::Triggered ? "triggered" : s == RuleState::NotTriggered ? "not_triggered" : "not_evaluable";
}

// One measured fact supporting or contradicting a finding.
struct RuleEvidence {
    std::string metric;           // what was measured
    std::string statistic;        // how it was reduced (median, peak, share ...)
    double value = 0.0;
    std::string unit;
    std::string source;           // presentmon | nvml | pdh | win32 | etw
    std::string scope = "system";
    std::int64_t startNs = 0;
    std::int64_t endNs = 0;
    bool supporting = true;
};

struct RuleOutcome {
    std::string ruleId;
    std::string title;
    RuleState state = RuleState::NotEvaluable;
    std::string classification;          // e.g. gpu_limited, not_triggered, not_evaluable
    Confidence confidence = Confidence::Unavailable;
    Severity severity = Severity::Info;
    std::string reason;                  // why it is not evaluable / what was checked
    std::vector<RuleEvidence> evidence;
    std::vector<std::string> alternatives;
    std::vector<std::string> limitations;
    std::string retest;                  // one reversible change
    std::string mitigation;              // manual, never automatic
    std::string plain;
    std::string technical;
    std::vector<std::int64_t> windows;   // supporting window indices
    double coverage = 0.0;               // supporting windows / windows the rule could be evaluated in
    std::optional<std::int64_t> startNs, endNs;   // span of the supporting region
};

void to_json(nlohmann::json& j, const RuleOutcome& r);

struct RuleInputs {
    const std::vector<WindowFeatures>& windows;
    const std::vector<HitchContext>& hitches;
    const SessionContext& session;
    const RulesConfig& config;
};

// Whether a window's intervals cluster at a cap; capped windows are excluded from D01 and D02.
bool windowIsCapped(const WindowFeatures& w, const RulesConfig& config);

// What limited the frame rate in one window, by the thresholds of D01, D02 and D11. `None`: no clear limit.
enum class Limit { None, Gpu, Cpu, Cap };
Limit limitOf(const WindowFeatures& w, const RulesConfig& config);

// Runs D01..D15 in order.
std::vector<RuleOutcome> evaluateRules(const RuleInputs& in);

// gpu_limited | cpu_side | capped | mixed | inconclusive | unavailable (at least `sessionAgreement` of the evaluable
// windows must agree on one class).
std::string sessionClass(const std::vector<WindowFeatures>& windows, const RulesConfig& config);

}  // namespace ludoris::analysis
