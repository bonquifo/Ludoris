#pragma once
// Contract with the optional deep analyzer: which external APIs are watched, and strict validation of the JSON the
// Ghidra export script writes (ludoris.deep_export/1.0) before any of it becomes evidence.
#include "inspection_service.h"

#include <string>
#include <vector>

namespace ludoris::inspection {

struct WatchedApi {
    const char* category;   // allocator | graphics | file_io | thread | sync
    const char* name;
    EvidenceArea area;
};
const std::vector<WatchedApi>& watchedApis();
// "<category>\t<name>" lines, the script's input.
std::string watchFileContents();

struct DeepExportLimits {
    std::size_t maxApis = 200;
    std::size_t maxFunctionsPerApi = 100;
    std::size_t maxSections = 96;
    std::size_t maxFileBytes = 4 * 1024 * 1024;
};

// Validates `document` against the schema and the watch list and converts it to evidence (source "ghidra").
// Anything unexpected (unknown schema, unknown API, wrong types, oversized lists) is a schema_mismatch error.
Result<DeepOutcome> evidenceFromDeepExport(const nlohmann::json& document, const std::string& sha256, const DeepExportLimits& limits = {});

}  // namespace ludoris::inspection
