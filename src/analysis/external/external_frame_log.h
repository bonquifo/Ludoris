#pragma once
// External frame-log reader (read-only cross-check input).
//
// Reads a per-frame log that ANOTHER tool produced and the user supplied: a PresentMon CSV (2.x default layout,
// --v2_metrics, --v1_metrics) or an NVIDIA FrameView per-frame log CSV. The reader is independent of the live capture
// pipeline (ludoris_analysis cannot link ludoris_capture) but follows the same conventions:
//   * columns are found by header NAME, case-insensitively, never by position;
//   * NA and blank cells are missing, never 0; a missing value is never turned into a number;
//   * CRLF and LF line ends, quoted cells, a UTF-8 BOM are accepted; UTF-16 is rejected with a clear error;
//   * a duration that is zero, negative or not finite is not a frame time: it is excluded and counted.
//
// Frame domains (never mixed; each is its own vector of milliseconds):
//   app_present  MsBetweenPresents      one value per distinct present (display-instance rows collapsed by
//                                       (SwapChainAddress, PresentId), or by start time when PresentId is 0; first row used)
//   displayed    MsBetweenDisplayChange displayed rows only (FrameView 'Dropped'=1 rows are excluded)
//   app_frame    MsBetweenAppStart (v2 'FrameTime')  only when that column exists
// plus the optional FrameView MsPCLatency series.
//
// Privacy: file paths and user names are never echoed. Errors and the report JSON contain fixed text and counts only;
// the Application text is reduced to a short ASCII label (no directory part).
#include "../../domain/result.h"

#include <nlohmann/json.hpp>

#include <cstdint>
#include <iosfwd>
#include <limits>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace ludoris::analysis::external {

enum class ExternalLogFormat { PresentMonV2Default, PresentMonV1, PresentMonV2Metrics, FrameView };
std::string_view formatName(ExternalLogFormat format);   // presentmon_v2_default | presentmon_v1 | presentmon_v2_metrics | frameview
std::optional<ExternalLogFormat> parseFormatName(std::string_view name);
void to_json(nlohmann::json& j, ExternalLogFormat format);

// Human-readable description of a format (which columns are used and what they mean); the no-argument overload
// describes all supported formats.
std::string describeFormat(ExternalLogFormat format);
std::string describeFormat();

// Hard ceilings: whatever the caller passes is clamped to these.
inline constexpr std::uint64_t kHardMaxBytes = 64ull * 1024 * 1024;
inline constexpr std::uint64_t kHardMaxRows = 10'000'000;
inline constexpr std::size_t kHardMaxColumns = 4096;
inline constexpr std::size_t kHardMaxStreams = 65'536;

struct ParseLimits {
    std::uint64_t maxBytes = kHardMaxBytes;
    std::uint64_t maxRows = 2'000'000;       // data records (header excluded)
    std::size_t maxColumns = 512;
    std::size_t maxRecordBytes = 64 * 1024;  // a longer record is skipped and counted (a longer header is an error)
    std::size_t maxStreams = 1024;           // distinct (ProcessID, SwapChainAddress) pairs
    std::size_t maxUnknownColumnsListed = 32;
};

struct ParseOptions {
    // When set, rows of any other ProcessID are counted (otherProcessRows) and skipped.
    std::optional<std::uint64_t> targetProcessId;
};

struct StreamKey {
    std::uint64_t processId = 0;
    std::uint64_t swapChainAddress = 0;
    auto operator<=>(const StreamKey&) const = default;
};

// Missing-timestamp markers inside TimedSeries (a missing timestamp is never 0).
inline constexpr double kMissingSeconds = std::numeric_limits<double>::quiet_NaN();
inline constexpr std::int64_t kMissingQpc = std::numeric_limits<std::int64_t>::min();

// One domain: values in ms. timeSeconds / timeQpc are either empty (the log has no such column) or exactly as long as
// valuesMs, holding the row's present-start timestamp (kMissingSeconds / kMissingQpc when that cell was unusable).
struct TimedSeries {
    std::vector<double> valuesMs;
    std::vector<double> timeSeconds;
    std::vector<std::int64_t> timeQpc;
    std::size_t size() const { return valuesMs.size(); }
    bool empty() const { return valuesMs.empty(); }
};

struct ExternalFrameSeries {
    StreamKey key;
    std::string application;            // short ASCII label, may be empty; never a path
    std::uint64_t rows = 0;             // data rows attributed to this stream (after the process filter)
    std::uint64_t presents = 0;         // distinct presents (display-instance rows collapsed)
    std::uint64_t droppedPresents = 0;  // presents that were never displayed
    std::uint64_t timestampRegressions = 0;
    TimedSeries appPresent;
    TimedSeries displayed;
    TimedSeries appFrame;
    TimedSeries pcLatency;              // FrameView MsPCLatency; empty outside supported titles
};

// Which source columns exist in the header (column absent is different from column present with all values missing).
struct ColumnAvailability {
    bool appPresent = false;
    bool displayed = false;
    bool appFrame = false;
    bool pcLatency = false;
    bool timeSeconds = false;
    bool timeQpc = false;
    bool presentId = false;
    bool dropped = false;
};

struct ExternalLogMetadata {
    std::optional<std::string> gpu;         // FrameView only; first non-missing value, short ASCII text
    std::optional<std::string> cpu;
    std::optional<std::string> resolution;
    std::optional<std::string> runtime;     // PresentRuntime / Runtime
};
void to_json(nlohmann::json& j, const ExternalLogMetadata& m);

// Counts only. The JSON form carries no application name, no path, no user name.
struct ExternalLogReport {
    ExternalLogFormat format = ExternalLogFormat::PresentMonV2Default;
    std::uint64_t bytesRead = 0;
    std::uint64_t columnCount = 0;
    std::uint64_t rowsRead = 0;               // data records, including rejected ones
    std::uint64_t rowsAccepted = 0;           // rows attributed to a stream
    std::uint64_t parseErrors = 0;            // rows rejected whole: wrong cell count, unreadable ProcessID/SwapChainAddress
    std::uint64_t unreadableCells = 0;        // non-numeric text in a numeric column (the cell is ignored)
    std::uint64_t otherProcessRows = 0;
    std::uint64_t duplicateRows = 0;
    std::uint64_t collapsedDisplayInstanceRows = 0;
    std::uint64_t droppedRows = 0;            // rows of presents that were not displayed
    std::uint64_t unknownDisplayStatusRows = 0;
    std::uint64_t invalidDurations = 0;       // zero, negative or not finite
    std::uint64_t invalidTimestamps = 0;
    std::uint64_t timestampRegressions = 0;
    std::uint64_t oversizedRecords = 0;
    std::uint64_t truncatedTailRows = 0;      // an unterminated last record, discarded
    std::uint64_t streams = 0;
    std::uint64_t knownIgnoredColumns = 0;    // documented columns (incl. sampled sensors) that are not used
    std::uint64_t unknownColumnCount = 0;
    bool utf8BomSeen = false;
    std::map<std::string, std::uint64_t> naCells;                  // canonical column name -> NA/blank cells
    std::map<std::string, std::uint64_t> invalidDurationsByColumn; // canonical column name -> count
    std::vector<std::string> unknownColumns;                       // sanitized names, at most maxUnknownColumnsListed
};
void to_json(nlohmann::json& j, const ExternalLogReport& r);

struct ExternalFrameLog {
    ExternalLogFormat format = ExternalLogFormat::PresentMonV2Default;
    ColumnAvailability columns;
    ExternalLogMetadata metadata;
    std::vector<ExternalFrameSeries> series;   // ordered by (ProcessID, SwapChainAddress)
    ExternalLogReport report;
};

// Parses a whole log. Never launches anything, never touches the file system. Errors (never a crash):
//   unsupported_format  UTF-16 input, or a header that matches no known layout
//   schema_mismatch     a known layout without its required columns (the missing names are fixed text)
//   parse_error         empty input (no header)
//   limit_exceeded      bytes, rows, columns, header size or stream count over the cap
//   io_error            the stream failed while reading
Result<ExternalFrameLog> parseExternalFrameLog(std::istream& input, const ParseLimits& limits = {},
                                               const ParseOptions& options = {});
Result<ExternalFrameLog> parseExternalFrameLog(std::string_view bytes, const ParseLimits& limits = {},
                                               const ParseOptions& options = {});

}  // namespace ludoris::analysis::external
