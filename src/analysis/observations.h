#pragma once
// What a recording observed besides frames and sensor values: the game's threads, the screen it was on, how its frames
// were presented and how the driver's shader caches changed. Read from session_facts and stream_present_modes.
#include "../domain/dto/capture.h"
#include "../storage/repositories.h"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace ludoris::analysis {

struct ThreadObservation {
    int number = 0;                        // order of first appearance in the recording
    std::uint32_t tid = 0;
    std::string name;                      // empty when the thread has none
    double firstSeconds = 0;
    std::optional<double> lastSeconds;
    std::optional<double> cpuSeconds;      // while it was watched
    std::optional<double> peakCores;
};

struct DisplayObservation {
    double atSeconds = 0;
    int width = 0;
    int height = 0;
    double refreshHz = 0;
    std::optional<bool> hdr;
    std::optional<double> maxRefreshHz;
};

// The most common way the frames of one stream were presented.
struct PresentationSummary {
    PresentModeKind mode = PresentModeKind::Unknown;
    double share = 0;                      // of the frames that reported a mode
    std::optional<int> syncInterval;       // the most common one
    std::optional<bool> allowsTearing;
    std::optional<std::uint32_t> flags;
};

struct Observations {
    std::vector<ThreadObservation> threads;
    bool threadsSampled = false;
    std::string threadSamplingNote;        // why threads were not sampled; empty when they were or nothing is known
    std::optional<int> peakThreadCount;
    std::vector<DisplayObservation> displays;
    std::optional<PresentationSummary> presentation;
    std::optional<double> shaderCacheBytesGrown;       // end minus start, over the caches measured both times
    std::optional<std::int64_t> shaderCacheFilesAdded;
    std::vector<storage::FactRow> facts;   // every fact of the session, for readers of other kinds
};

// `streamSid` chooses the stream whose presentation is summarised; absent: none.
Result<Observations> loadObservations(storage::Connection& db, const SessionId& session, std::optional<std::int64_t> streamSid);

// "in exclusive full screen" and the like; empty when the mode is unknown.
std::string windowModeText(PresentModeKind mode);
// VSync as the sync interval suggests it; nullopt when not reported.
std::optional<bool> vsyncOf(const PresentationSummary& p);

}  // namespace ludoris::analysis
