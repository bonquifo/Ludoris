#pragma once
// The session report (screen 09) and the trace inspector (screen 10). Every sentence is assembled from stored
// measurements; where the recording does not establish a cause, the text says so.
#include "traits_explain.h"
#include "sessions.h"

#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace ludoris::application {

struct ChartBucket {
    double seconds = 0;                        // middle of the bucket
    std::optional<double> meanMs, maxMs;       // absent = no frame in this bucket (drawn as a gap)
};

struct Spike {
    double seconds = 0;
    double ms = 0;
};

struct ReportView {
    SessionId session;
    GameId game;
    std::string gameName;
    std::string subtitle;                      // "Game / 12 min / 4K · High"
    bool detailed = false;
    std::optional<double> avgFps, onePercentLowFps, p99Ms, targetFps;
    // Frames that reached the screen (the displayed series), and the share of drawn frames that never did (0..1).
    std::optional<double> shownFps, shownOnePercentLowFps, neverShownShare;
    std::vector<ChartBucket> chart;
    double seconds = 0;
    std::vector<Spike> spikes;                 // one per hitch event, at its longest frame
    std::optional<double> stallShare;          // stall rate: the share (0..1) of the recorded time spent in stalled frames
    std::optional<double> gpuBusyMedianMs;
    std::optional<double> gpuBusyShare;        // of the median frame, 0..1
    std::optional<std::int64_t> vramPeakBytes, vramTotalBytes;
    std::string vramScope;                     // "this game" or "whole card"
    std::string headline, headlineText;
    std::optional<double> inspectSeconds;      // the longest stall
    std::vector<std::string> notes;            // limits of this recording
    std::vector<TraitItem> observed;           // what this recording alone showed about the game
};

Result<ReportView> loadReport(storage::Store& store, const SessionId& session);

struct TraceTrack {
    std::string name;
    std::string value;                         // at the selected moment
    std::string note;                          // sampling or why it is unavailable
    std::vector<std::pair<double, double>> points;   // {session seconds, value} inside the window
    bool available = false;
};

struct TraceView {
    SessionId session;
    GameId game;
    std::string subtitle;
    double fromSeconds = 0, toSeconds = 0, seconds = 0;   // window and recording length
    std::vector<TraceTrack> tracks;
    std::optional<double> selectedSeconds, selectedMs;
    std::string overText;                      // "31.1 ms over budget"
    std::string coincided;
    std::string cause;
    std::string causeTag;                      // empty, or "Needs another test" / "Likely" / "Possible"
    std::vector<Spike> spikes;                 // every stall of the recording, for stepping through them
};

struct TraceRequest {
    std::optional<double> centerSeconds;       // default: the longest stall, else the longest frame
    double spanSeconds = 4.0;                  // 0.5 .. 60
    std::optional<double> selectedSeconds;     // default: the longest frame in the window
};

Result<TraceView> loadTrace(storage::Store& store, const SessionId& session, const TraceRequest& request = {});

}  // namespace ludoris::application
