#pragma once
// B3.4: PresentMon CSV rows -> FrameSamples.
//
// Domains (never mixed, each sample carries exactly one):
//   app_frame   MsBetweenAppStart (v2: FrameTime)           one sample per distinct present
//   app_present MsBetweenPresents                           one sample per distinct present
//   displayed   MsBetweenDisplayChange                      one sample per DISPLAYED row (display instances all count)
// PresentMon's default mode writes one row per display instance, so rows sharing (SwapChainAddress, PresentId, TimeInQPC) are
// collapsed into ONE app-domain frame (the first row of the present is the one used) while the displayed domain keeps every
// displayed row. Rows identical in (PresentId, display time, display source, layer) are exact duplicates: dropped and
// counted. Equal durations are legitimate and never deduplicated.
// Missing values are std::nullopt, never 0: NA and blank cells, and the "CPU/GPU values are written as 0 when missing"
// rule (a 0 in MsCPUBusy/MsCPUWait/MsGPUBusy/MsGPUWait counts as missing whenever MsBetweenAppStart is 0 or NA).
// CPU/GPU fields describe the present, so both app-domain samples of a present carry the same values (a consumer works
// inside one domain and never pools samples across domains).
// A duration that is zero, negative or not finite is not a frame time: the sample is not emitted and the row is counted.
// All timestamps are the row's TimeInQPC (present start) converted to elapsed ns by the SessionClock.
#include "../capture_events.h"
#include "../session_clock.h"
#include "csv_stream.h"
#include "field_map.h"
#include "stream_registry.h"

#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <tuple>
#include <unordered_map>

namespace ludoris::capture::presentmon {

struct NormalizerConfig {
    SessionId session;
    // Rows of any other ProcessID are counted and skipped. pid 0 accepts every process (replay of arbitrary files).
    ProcessIdentity target;
    SessionClock clock = SessionClock::fromMetadata(ClockMetadata{});
    ICaptureSink* sink = nullptr;              // not owned; must outlive the pipeline
    std::int64_t qpcToleranceTicks = 0;        // regression tolerance per stream
};

struct IngestStats {
    std::uint64_t bytesRead = 0;
    std::uint64_t rowsRead = 0;                // data rows (the header is not counted)
    std::uint64_t parseErrors = 0;             // wrong column count, unreadable numbers, clock overflow
    std::uint64_t foreignProcessRows = 0;
    std::uint64_t duplicateRowsDropped = 0;
    std::uint64_t presentsSeen = 0;            // distinct presents (collapsed display instances)
    std::uint64_t droppedPresents = 0;         // presents that were never displayed
    std::uint64_t framesAppFrame = 0;
    std::uint64_t framesAppPresent = 0;
    std::uint64_t framesDisplayed = 0;
    std::uint64_t invalidDurations = 0;        // zero, negative or not finite
    std::uint64_t zeroAsMissing = 0;           // CPU/GPU 0 values treated as not available
    // Rows whose MsBetweenSimulationStart cell holds a number / a non-zero number. A game that emits Reflex or PC Latency
    // markers is expected to fill this column; the interpretation is recorded as a fact and validated against real logs.
    std::uint64_t simulationStartNumeric = 0;
    std::uint64_t simulationStartNonzero = 0;
    std::uint64_t qpcRegressions = 0;
    std::uint64_t oversizedRecords = 0;
    std::uint64_t discardedTailRecords = 0;    // a row cut off at end of stream
    std::map<std::string, std::uint64_t> naCounts;   // logical column -> NA/blank cells
    std::string layout;                        // "default" | "v2_metrics" | "v1_metrics" once the header was read
    std::vector<std::string> unusedColumns;
    std::optional<Error> schemaError;
    bool utf16Detected = false;
};
void to_json(nlohmann::json& j, const IngestStats& s);

// Turns data rows into samples. Single-threaded (owned by the reader thread).
class FrameNormalizer {
public:
    FrameNormalizer(NormalizerConfig config, FieldMap map, StreamRegistry& registry);
    void onRow(const CsvStreamParser::Record& row);
    // Counters accumulated so far (the pipeline adds byte and parser counters).
    const IngestStats& stats() const { return stats_; }
    IngestStats& mutableStats() { return stats_; }

private:
    struct StreamState {
        QpcMonitor monitor;
        // A present is identified by (PresentId, present start QPC): PresentMon 2.6.1 writes PresentId 0 on every row of real
        // captures, so the id alone cannot tell presents apart, while all display instances of one present share the QPC.
        using PresentKey = std::pair<std::uint64_t, std::int64_t>;
        std::deque<PresentKey> presentOrder;
        std::set<PresentKey> presents;
        // present id, present QPC, display time known?, display time (ms after present start), display source, layer
        using DupKey = std::tuple<std::uint64_t, std::int64_t, bool, double, std::string, std::string>;
        std::deque<DupKey> dupOrder;
        std::set<DupKey> dups;
        bool runtimeNoted = false;
        explicit StreamState(std::int64_t tolerance) : monitor(tolerance) {}
    };
    void emitEvent(const char* kind, std::int64_t qpc, nlohmann::json detail);
    void rowError(const char* reason);

    NormalizerConfig config_;
    FieldMap map_;
    StreamRegistry& registry_;
    IngestStats stats_;
    std::unordered_map<std::string, std::unique_ptr<StreamState>> streams_;
    std::uint64_t sequence_ = 0;
};

// Byte stream in, frames out: header detection, parsing and normalization behind one object. Thread-compatible: one
// thread feeds; stats() may be called from any thread.
class PresentMonCsvIngest {
public:
    PresentMonCsvIngest(NormalizerConfig config, StreamRegistry& registry) : config_(std::move(config)), registry_(registry) {}

    void feed(std::string_view bytes);
    // End of stream: discards a truncated trailing row and publishes the final counters.
    void finish();

    IngestStats stats() const;
    bool failed() const;     // the header was rejected (schema mismatch) or the stream is UTF-16

private:
    void handleRecord(const CsvStreamParser::Record& record);
    void publish();

    NormalizerConfig config_;
    StreamRegistry& registry_;
    CsvStreamParser parser_;
    std::unique_ptr<FrameNormalizer> normalizer_;
    std::uint64_t bytes_ = 0;
    std::optional<Error> schemaError_;
    std::string layout_;
    std::vector<std::string> unused_;

    mutable std::mutex statsMutex_;
    IngestStats published_;
};

}  // namespace ludoris::capture::presentmon
