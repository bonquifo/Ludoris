#pragma once
// Estimates of how a game works, seen from outside (GAME_INSIGHT_PLAN WP6, Appendix A). Pure functions: inspection rows,
// settings and what each recording observed go in; one item per question comes out, with how sure it is, what it rests
// on and what speaks against it. No text for the player is made here.
#include "../observations.h"
#include "../../domain/enum_traits.h"

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace ludoris {

enum class TraitLevel { Unknown, Possible, Likely, Observed };
LUDORIS_ENUM(TraitLevel, {TraitLevel::Unknown, "unknown"}, {TraitLevel::Possible, "possible"}, {TraitLevel::Likely, "likely"},
             {TraitLevel::Observed, "observed"})

enum class TraitGroup { Graphics, Processor, Memory, Loading, Pacing, Libraries, Protection };
LUDORIS_ENUM(TraitGroup, {TraitGroup::Graphics, "graphics"}, {TraitGroup::Processor, "processor"}, {TraitGroup::Memory, "memory"},
             {TraitGroup::Loading, "loading"}, {TraitGroup::Pacing, "pacing"}, {TraitGroup::Libraries, "libraries"},
             {TraitGroup::Protection, "protection"})

// Why an item has no answer.
enum class TraitUnknown { NotRecorded, NeedsAdministrator, NotInspected, NoSettings, EncryptedCode, NotReported, ThreadsSkipped };
LUDORIS_ENUM(TraitUnknown, {TraitUnknown::NotRecorded, "not_recorded"}, {TraitUnknown::NeedsAdministrator, "needs_administrator"},
             {TraitUnknown::NotInspected, "not_inspected"}, {TraitUnknown::NoSettings, "no_settings"},
             {TraitUnknown::EncryptedCode, "encrypted_code"}, {TraitUnknown::NotReported, "not_reported"},
             {TraitUnknown::ThreadsSkipped, "threads_skipped"})

}  // namespace ludoris

namespace ludoris::analysis::traits {

inline constexpr const char* kTraitsVersion = "traits/1.0.0";

using Level = TraitLevel;
using Group = TraitGroup;
using Why = TraitUnknown;

// Source letters of Appendix A: P PresentMon, S sensors, T threads, D display, F files, G settings, K detailed
// recording, X guided experiment.
struct Source {
    char letter = 'P';
    std::string what;        // the measured or stored value, short, e.g. "composed_flip", "d3d12.dll"
    std::string sessionId;   // empty for files, settings and experiments
    std::string ruleId;      // the inspection rule, for file rows
};

struct Trait {
    std::string id;
    Group group = Group::Graphics;
    std::string value;                        // a short code; empty when unknown
    std::map<std::string, double> numbers;
    std::vector<std::string> names;
    Level level = Level::Unknown;
    std::vector<Source> sources, against;
    std::optional<Why> why;                   // set exactly when level is Unknown
    std::string experiment;                   // the guided experiment that would settle it; empty when none
};

struct FileItem {
    std::string ruleId;
    std::string area;        // inspection evidence area, e.g. "graphics_api"
    std::string source;      // pe_import | pe_delay_import | file_scan | signature ...
    std::string module;      // empty when not tied to one
    std::string label;
    bool strong = false;
};

struct SettingValue {
    std::string meaning;     // a settings meaning ("frame_cap", "vsync", ...) or "gsync", "low_latency"
    std::string key;         // as written
    std::string value;       // as written
    std::string source;      // "game settings" | "NVIDIA profile" | "Windows"
};

struct FindingFact {
    std::string ruleId;
    std::string classification;
    std::map<std::string, double> evidence;   // metric -> value
};

struct Recording {
    std::string sessionId;
    std::string route;                        // the player's route name; runs of the same route are comparable
    double seconds = 0;
    bool detailed = false;                    // made with the kernel trace
    std::map<std::uint32_t, std::string> functionNames;   // of the sampled offsets, when deeper analysis named them
    Observations observed;
    std::vector<SettingValue> settings;
    std::vector<FindingFact> findings;        // triggered ones
    std::optional<bool> frameGenerationOn;

    std::optional<double> drawnFps, shownFps;
    std::optional<double> untilDisplayedMs, inPresentMs, gpuLatencyMs, animationErrorMs;   // averages
    std::optional<double> pcLatencyMs;                         // average, from games that send PC Latency events
    std::optional<double> gpu3dPercent, gpuComputePercent, gpuCopyPercent;
    std::optional<double> busiestThreadCores;                       // 95th percentile over the recording
    std::optional<double> processCores;                             // average
    std::optional<double> privateStart, privateEarly, privateEnd, privatePeak, virtualPeak;   // early: after a quarter
    std::optional<double> vramPeak, vramCapacity;
    std::optional<double> readBytesEarly, readBytesLater;           // first quarter, the other three
    std::optional<double> hardFaults;                               // detailed only
    std::vector<int> busiestInSlowSeconds;      // the busiest thread's number in each second that held a slowest frame
};

struct ExperimentResult {
    std::string id;          // gpu_limit | cpu_limit | vram | loading | shader | memory_growth | display_cap | interference
    bool clear = false;      // the change made a difference beyond run-to-run noise (or clearly none)
    bool supports = false;   // the difference is the one the question asked about
};

struct Inputs {
    bool inspected = false;
    bool encryptedCode = false;
    bool antiCheat = false;
    std::string engine;                         // unity | unreal, when the game's files say so
    std::vector<FileItem> files;
    std::vector<SettingValue> settingsNow;
    std::vector<Recording> recordings;        // oldest first
    std::vector<ExperimentResult> experiments;
};

// Every item of the catalogue, in a fixed order.
std::vector<Trait> evaluate(const Inputs& in);

}  // namespace ludoris::analysis::traits
