#pragma once
// B3.4: maps the columns of a PresentMon CSV to the logical fields Ludoris uses. Columns are found by header NAME
// (case-insensitive), never by position. Three layouts are known:
//   Default  - PresentMon 2.6.1 console with the Ludoris argument vector (the layout verified against the 2.6.1 source)
//   V2       - `--v2_metrics`
//   V1       - `--v1_metrics`
// An unrecognized header, or a recognized layout that lacks a required column, is a schema_mismatch error that names
// the columns.
#include "../../domain/result.h"

#include <string>
#include <string_view>
#include <vector>

namespace ludoris::capture::presentmon {

enum class CsvLayout { Default, V2, V1 };
std::string_view layoutName(CsvLayout layout);

inline constexpr int kNoColumn = -1;

struct FieldMap {
    CsvLayout layout = CsvLayout::Default;
    std::size_t columnCount = 0;

    // Required in every layout.
    int processId = kNoColumn;
    int swapChain = kNoColumn;
    int qpcTime = kNoColumn;          // TimeInQPC (default), CPUStartQPC (v2), QPCTime (v1): raw QPC ticks
    // Durations in ms. A column that does not exist in a layout stays kNoColumn: that domain is unavailable.
    int betweenAppStart = kNoColumn;       // app_frame domain
    int betweenPresents = kNoColumn;       // app_present domain
    int betweenDisplayChange = kNoColumn;  // displayed domain
    int untilDisplayed = kNoColumn;        // NA means not displayed (drop detection)
    // Optional.
    int application = kNoColumn;
    int presentRuntime = kNoColumn;
    int presentId = kNoColumn;        // required in the Default layout (written by --write_display_metadata)
    int vidPnSourceId = kNoColumn;
    int layerIndex = kNoColumn;
    int droppedFlag = kNoColumn;      // v1 "Dropped" column (0/1)
    int betweenSimulationStart = kNoColumn;   // app-emitted simulation-start marker interval (Default layout only)
    int cpuBusy = kNoColumn;
    int cpuWait = kNoColumn;
    int gpuBusy = kNoColumn;
    int gpuWait = kNoColumn;
    int frameType = kNoColumn;
    // Presentation settings and timings (optional in every layout).
    int syncInterval = kNoColumn;
    int presentFlags = kNoColumn;
    int allowsTearing = kNoColumn;
    int presentMode = kNoColumn;
    int inPresentApi = kNoColumn;
    int gpuLatency = kNoColumn;
    int gpuTime = kNoColumn;
    int animationError = kNoColumn;
    int pcLatency = kNoColumn;
    int hybridPresent = kNoColumn;

    std::vector<std::string> unknownColumns;   // present in the header but not used by Ludoris (informational)

    bool hasPresentId() const { return presentId != kNoColumn; }
};

// Detects the layout and builds the map. Errors: SchemaMismatch (message names the missing columns / the header).
Result<FieldMap> buildFieldMap(const std::vector<std::string>& header);

// The documented header written by PresentMon 2.6.1 for the Ludoris argument vector (also used by tests and replay).
const std::vector<std::string>& defaultHeaderColumns();

}  // namespace ludoris::capture::presentmon
