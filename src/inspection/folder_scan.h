#pragma once
// Bounded, read-only enumeration of the selected install folder. Never opens archives or reads file contents.
#include "../domain/result.h"
#include "rules.h"

#include <chrono>
#include <filesystem>
#include <map>
#include <stop_token>
#include <string>
#include <vector>

namespace ludoris::inspection {

struct FolderScanLimits {
    int maxDepth = 4;
    std::int64_t maxEntries = 50'000;
    std::chrono::seconds budget{30};
};

struct CategoryCount {
    std::int64_t count = 0;
    std::int64_t bytes = 0;
};

struct FolderScan {
    std::vector<ScanEntry> entries;                         // sorted by relPath (case-insensitive), deterministic
    std::map<std::string, CategoryCount> archivesByExtension;   // e.g. ".pak"
    CategoryCount archives;
    CategoryCount dlls;
    CategoryCount executables;
    std::vector<std::string> knownRuntimeLibraries;         // names of recognized runtime DLLs present
    std::int64_t filesVisited = 0;
    std::int64_t directoriesVisited = 0;
    std::int64_t reparsePointsSkipped = 0;
    bool truncated = false;                                 // entry limit reached
    bool timedOut = false;
    bool canceled = false;
    int depthLimit = 0;
};
void to_json(nlohmann::json& j, const FolderScan& s);

// `root` must be the folder containing the chosen executable. Counts and names only; no contents.
Result<FolderScan> scanInstallFolder(const std::filesystem::path& root, const FolderScanLimits& limits, std::stop_token stop);

}  // namespace ludoris::inspection
