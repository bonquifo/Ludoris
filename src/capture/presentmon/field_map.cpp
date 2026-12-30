#include "field_map.h"

#include <algorithm>
#include <cctype>
#include <initializer_list>
#include <set>

namespace ludoris::capture::presentmon {

std::string_view layoutName(CsvLayout layout) {
    switch (layout) {
        case CsvLayout::Default: return "default";
        case CsvLayout::V2: return "v2_metrics";
        case CsvLayout::V1: return "v1_metrics";
    }
    return "unknown";
}

const std::vector<std::string>& defaultHeaderColumns() {
    static const std::vector<std::string> header = {
        "Application", "ProcessID", "SwapChainAddress", "PresentRuntime", "SyncInterval", "PresentFlags", "VidPnSourceId",
        "LayerIndex", "AllowsTearing", "PresentMode", "TimeInQPC", "MsBetweenSimulationStart", "MsBetweenPresents",
        "MsBetweenDisplayChange", "MsInPresentAPI", "MsRenderPresentLatency", "MsUntilDisplayed", "CPUStartQPC",
        "MsBetweenAppStart", "MsCPUBusy", "MsCPUWait", "MsGPULatency", "MsGPUTime", "MsGPUBusy", "MsGPUWait",
        "MsAnimationError", "AnimationTime", "MsFlipDelay", "PresentId"};
    return header;
}

namespace {

std::string lower(std::string_view s) {
    std::string out(s);
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

std::string cleanName(const std::string& raw) {
    std::string s = raw;
    if (s.size() >= 3 && static_cast<unsigned char>(s[0]) == 0xEF && static_cast<unsigned char>(s[1]) == 0xBB &&
        static_cast<unsigned char>(s[2]) == 0xBF)
        s.erase(0, 3);
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.pop_back();
    std::size_t start = 0;
    while (start < s.size() && std::isspace(static_cast<unsigned char>(s[start]))) ++start;
    return s.substr(start);
}

struct Entry {
    int FieldMap::* member;
    std::vector<const char*> names;
    bool required;
};

std::vector<Entry> entriesFor(CsvLayout layout) {
    switch (layout) {
        case CsvLayout::Default:
            return {{&FieldMap::processId, {"ProcessID"}, true},
                    {&FieldMap::swapChain, {"SwapChainAddress"}, true},
                    {&FieldMap::qpcTime, {"TimeInQPC"}, true},
                    {&FieldMap::betweenAppStart, {"MsBetweenAppStart"}, true},
                    {&FieldMap::betweenPresents, {"MsBetweenPresents"}, true},
                    {&FieldMap::betweenDisplayChange, {"MsBetweenDisplayChange"}, true},
                    {&FieldMap::untilDisplayed, {"MsUntilDisplayed"}, true},
                    {&FieldMap::presentId, {"PresentId"}, true},
                    {&FieldMap::application, {"Application"}, false},
                    {&FieldMap::presentRuntime, {"PresentRuntime"}, false},
                    {&FieldMap::vidPnSourceId, {"VidPnSourceId"}, false},
                    {&FieldMap::layerIndex, {"LayerIndex"}, false},
                    {&FieldMap::betweenSimulationStart, {"MsBetweenSimulationStart"}, false},
                    {&FieldMap::cpuBusy, {"MsCPUBusy"}, false},
                    {&FieldMap::cpuWait, {"MsCPUWait"}, false},
                    {&FieldMap::gpuBusy, {"MsGPUBusy"}, false},
                    {&FieldMap::gpuWait, {"MsGPUWait"}, false},
                    {&FieldMap::frameType, {"FrameType"}, false},
                    {&FieldMap::syncInterval, {"SyncInterval"}, false},
                    {&FieldMap::presentFlags, {"PresentFlags"}, false},
                    {&FieldMap::allowsTearing, {"AllowsTearing"}, false},
                    {&FieldMap::presentMode, {"PresentMode"}, false},
                    {&FieldMap::inPresentApi, {"MsInPresentAPI"}, false},
                    {&FieldMap::gpuLatency, {"MsGPULatency"}, false},
                    {&FieldMap::gpuTime, {"MsGPUTime"}, false},
                    {&FieldMap::animationError, {"MsAnimationError"}, false},
                    {&FieldMap::pcLatency, {"MsPCLatency"}, false},
                    {&FieldMap::hybridPresent, {"HybridPresent"}, false}};
        case CsvLayout::V2:
            return {{&FieldMap::processId, {"ProcessID"}, true},
                    {&FieldMap::swapChain, {"SwapChainAddress"}, true},
                    {&FieldMap::qpcTime, {"CPUStartQPC"}, true},
                    {&FieldMap::betweenAppStart, {"FrameTime"}, true},
                    {&FieldMap::untilDisplayed, {"DisplayLatency"}, true},
                    {&FieldMap::presentId, {"PresentId"}, false},
                    {&FieldMap::application, {"Application"}, false},
                    {&FieldMap::presentRuntime, {"PresentRuntime"}, false},
                    {&FieldMap::vidPnSourceId, {"VidPnSourceId"}, false},
                    {&FieldMap::layerIndex, {"LayerIndex"}, false},
                    {&FieldMap::cpuBusy, {"CPUBusy"}, false},
                    {&FieldMap::cpuWait, {"CPUWait"}, false},
                    {&FieldMap::gpuBusy, {"GPUBusy"}, false},
                    {&FieldMap::gpuWait, {"GPUWait"}, false},
                    {&FieldMap::frameType, {"FrameType"}, false},
                    {&FieldMap::syncInterval, {"SyncInterval"}, false},
                    {&FieldMap::presentFlags, {"PresentFlags"}, false},
                    {&FieldMap::allowsTearing, {"AllowsTearing"}, false},
                    {&FieldMap::presentMode, {"PresentMode"}, false},
                    {&FieldMap::inPresentApi, {"InPresentAPI", "MsInPresentAPI"}, false},
                    {&FieldMap::gpuLatency, {"GPULatency", "MsGPULatency"}, false},
                    {&FieldMap::gpuTime, {"GPUTime", "MsGPUTime"}, false},
                    {&FieldMap::animationError, {"AnimationError", "MsAnimationError"}, false}};
        case CsvLayout::V1:
            return {{&FieldMap::processId, {"ProcessID"}, true},
                    {&FieldMap::swapChain, {"SwapChainAddress"}, true},
                    {&FieldMap::qpcTime, {"QPCTime", "TimeInQPC"}, true},
                    {&FieldMap::betweenPresents, {"MsBetweenPresents"}, true},
                    {&FieldMap::betweenDisplayChange, {"MsBetweenDisplayChange"}, true},
                    {&FieldMap::untilDisplayed, {"MsUntilDisplayed"}, true},
                    {&FieldMap::presentId, {"PresentId"}, false},
                    {&FieldMap::application, {"Application"}, false},
                    {&FieldMap::presentRuntime, {"Runtime"}, false},
                    {&FieldMap::vidPnSourceId, {"VidPnSourceId"}, false},
                    {&FieldMap::layerIndex, {"LayerIndex"}, false},
                    {&FieldMap::droppedFlag, {"Dropped"}, false},
                    {&FieldMap::syncInterval, {"SyncInterval"}, false},
                    {&FieldMap::presentFlags, {"PresentFlags"}, false},
                    {&FieldMap::allowsTearing, {"AllowsTearing"}, false},
                    {&FieldMap::presentMode, {"PresentMode"}, false},
                    {&FieldMap::inPresentApi, {"MsInPresentAPI"}, false}};
    }
    return {};
}

std::string join(const std::vector<std::string>& v) {
    std::string out;
    for (std::size_t i = 0; i < v.size(); ++i) {
        if (i) out += ", ";
        out += v[i];
    }
    return out;
}

}  // namespace

Result<FieldMap> buildFieldMap(const std::vector<std::string>& rawHeader) {
    std::vector<std::string> header;
    header.reserve(rawHeader.size());
    for (const auto& h : rawHeader) header.push_back(cleanName(h));
    std::set<std::string> present;
    for (const auto& h : header) present.insert(lower(h));
    const auto has = [&](const char* name) { return present.count(lower(name)) > 0; };

    CsvLayout layout;
    if (has("FrameTime")) {
        layout = CsvLayout::V2;
    } else if (has("Runtime") && !has("PresentRuntime")) {
        layout = CsvLayout::V1;
    } else if (has("PresentRuntime") || has("MsBetweenAppStart") || has("MsBetweenPresents") || has("TimeInQPC")) {
        layout = CsvLayout::Default;
    } else {
        std::vector<std::string> shown(header.begin(), header.begin() + std::min<std::size_t>(header.size(), 12));
        return makeError(ErrorCode::SchemaMismatch, Subsystem::Capture,
                         "The PresentMon output has an unrecognized header; none of the known layouts match.",
                         "columns: " + join(shown) + (header.size() > shown.size() ? ", ..." : ""), false,
                         "Check that the pinned PresentMon 2.6.1 binary is used with the documented arguments.");
    }

    FieldMap map;
    map.layout = layout;
    map.columnCount = header.size();
    std::set<std::string> known;
    std::vector<std::string> missing;
    for (const Entry& e : entriesFor(layout)) {
        int found = kNoColumn;
        for (const char* name : e.names) {
            const std::string want = lower(name);
            known.insert(want);
            for (std::size_t i = 0; i < header.size(); ++i) {
                if (lower(header[i]) == want) {
                    found = static_cast<int>(i);
                    break;
                }
            }
            if (found != kNoColumn) break;
        }
        map.*(e.member) = found;
        if (found == kNoColumn && e.required) missing.push_back(*e.names.begin());
    }
    if (!missing.empty()) {
        std::string hint;
        if (std::find(missing.begin(), missing.end(), "TimeInQPC") != missing.end() || std::find(missing.begin(), missing.end(), "QPCTime") != missing.end())
            hint = " (was --qpc_time omitted?)";
        else if (std::find(missing.begin(), missing.end(), "PresentId") != missing.end())
            hint = " (was --write_display_metadata omitted?)";
        return makeError(ErrorCode::SchemaMismatch, Subsystem::Capture,
                         "The PresentMon output is missing required columns: " + join(missing) + hint + ".",
                         "layout " + std::string(layoutName(layout)) + ", " + std::to_string(header.size()) + " columns", false,
                         "Use the pinned PresentMon 2.6.1 binary with the documented arguments.");
    }
    for (const auto& h : header) {
        if (!known.count(lower(h))) map.unknownColumns.push_back(h);
    }
    return map;
}

}  // namespace ludoris::capture::presentmon
