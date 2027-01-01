#pragma once
// How one recording's work moved through the PC: numbers per part over a chosen stretch of the recording, marks taken
// only from the recording's findings, and what set the pace. A value that was not measured is absent with a status.
#include "../analysis/game/summary_types.h"
#include "../storage/store.h"
#include "pc_model.h"

#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace ludoris::application {

struct FlowWindow {
    enum class Kind { Whole, Range, Slowest, Finding };
    Kind kind = Kind::Whole;
    double fromSeconds = 0, toSeconds = 0;     // Range
    std::string ruleId;                        // Finding
};

struct FlowValue {
    std::string id;                            // "gpu.util"
    std::string label;                         // "GPU busy"
    std::string unit;                          // "percent", "bytes", "watts", ...
    std::optional<double> average, p95, maximum;
    MetricStatus status = MetricStatus::NotCollected;
    std::string source;
    std::string note;                          // what exactly was counted, or why nothing was
};

struct FlowPart {
    std::string id;                            // disk | memory | cpu | pcie | gpu | display | other
    std::string title;
    std::string componentId;                   // the drawn part; empty when the drawing has none
    std::vector<FlowValue> values;

    const FlowValue* find(const std::string& valueId) const;
};

struct FlowCore {
    std::string id;                            // "<group>,<number>"
    double averagePercent = 0;
};

struct FlowMark {
    std::string partId;                        // a part, or "timeline"
    std::string ruleId;
    std::string findingId;
    std::string severity;
    std::string confidence;
    std::string text;
    int recordings = 0, of = 0;                // over several recordings: found in this many of them
};

struct FlowSecond {
    double seconds = 0;                        // end of the second
    std::optional<double> frameMs;             // the slowest frame in it
    std::optional<double> gpuPercent, cpuCores, diskBytesPerSecond;
};

struct FlowView {
    SessionId session;
    GameId game;
    std::string windowText;                    // "The whole recording", "The slowest moments", ...
    double seconds = 0;                        // the stretch looked at
    double recordingSeconds = 0;
    std::vector<std::pair<double, double>> intervals;   // that stretch, in session seconds
    std::string paceBy;                        // gpu | cpu | display_cap | not_determined
    std::string paceText;
    PcModel model;
    std::vector<FlowPart> parts;               // disk, memory, cpu, pcie, gpu, display, other: the order work flows
    std::vector<FlowCore> cores;
    std::vector<FlowMark> marks;
    // Over a game's recordings: what the summary says about each part ("disk", "gpu", ...). It decides the colour
    // and the badge; findings then only add to the tooltip.
    bool judged = false;
    std::vector<analysis::game::PartState> states;
    std::vector<FlowSecond> series;            // the whole recording, for the timeline

    const FlowPart* part(const std::string& id) const;
};

Result<FlowView> loadFlow(storage::Store& store, const SessionId& session, const FlowWindow& window = {});

// What set the pace, going by one recording's findings.
struct Pace {
    std::string by = "not_determined";         // gpu | cpu | display_cap | not_determined
    std::string text = "What set the pace could not be determined";
};
Pace paceFrom(const nlohmann::json& findings);

// The same figures over several recordings made on the same hardware and settings: every reading counts once, so a
// longer recording weighs more. The PC is drawn from the newest one. Marks, pace and the timeline are left empty.
Result<FlowView> loadPooledFlow(storage::Store& store, const std::vector<SessionId>& sessions);
// The parts of the PC a rule's finding is about ("disk", "gpu", ..., or "timeline").
std::vector<std::string> partsOfRule(const std::string& ruleId);

// "85 %", "12.4 GB", "a dash" when absent.
std::string flowValueText(const FlowValue& value, bool peak = false);

void to_json(nlohmann::json& j, const FlowView& view);

}  // namespace ludoris::application
