#pragma once
// S1: read-only static inspection of a user-selected executable and its install folder. Produces evidence rows,
// each with a source, location and rule version. Never launches, maps or modifies the program.
#include "../domain/dto/game.h"
#include "../domain/dto/inspection.h"
#include "../storage/store.h"
#include "folder_scan.h"
#include "rules.h"
#include "signatures/signature_scan.h"
#include "version_info.h"

#include <filesystem>
#include <functional>
#include <optional>
#include <stop_token>

namespace ludoris::inspection {

inline constexpr const char* kInspectorVersion = "ludoris-inspector/1.1.0";

struct InspectOptions {
    bool hash = true;                   // streaming SHA-256 of the chosen executable only
    bool folderScan = true;
    bool signatures = true;             // names in the program files, and whether its code is stored encrypted
    SignatureLimits signatureLimits;
    bool deep = false;                  // optional offline analysis (needs the deep adapter and explicit authorization)
    bool confirmAuthorized = false;     // the user confirms they are authorized to analyze this build
    std::optional<std::filesystem::path> pathOverride;   // for games whose path was not saved
    FolderScanLimits folderLimits;
    std::function<void(std::uint64_t hashedBytes, std::uint64_t totalBytes)> onHashProgress;
};

struct InspectionRecord {
    InspectionId id;
    BuildId buildId;
    GameId gameId;
    InspectionStatus status = InspectionStatus::Running;
    bool historical = false;
    UtcMicros startedUtc;
    std::optional<UtcMicros> completedUtc;
    std::string inspectorVersion;
    std::string rulesetVersion;
    nlohmann::json facts = nlohmann::json::object();   // file, pe, folder, signing, summary, notes, deep
};
void to_json(nlohmann::json& j, const InspectionRecord& r);

struct InspectionResult {
    InspectionRecord record;
    GameBuild build;
    std::vector<InspectionEvidence> evidence;
};
void to_json(nlohmann::json& j, const InspectionResult& r);

// Optional deep analyzer (e.g. Ghidra). Implementations live outside this library's core and must obey the
// refusal rules enforced by the service before they are ever called.
struct DeepOutcome {
    std::vector<InspectionEvidence> evidence;
    std::vector<std::string> notes;        // e.g. isolation observations, analysis timeout
    bool analysisIncomplete = false;       // the analyzer stopped early; the evidence is a lower bound
    nlohmann::json details = nlohmann::json::object();   // bounded facts (sections, tool versions) for the inspection record
};

class IDeepAnalyzer {
public:
    virtual ~IDeepAnalyzer() = default;
    // Whether this program can be analyzed here and now, and if not, why.
    virtual MetricStatus capabilityStatus(const std::filesystem::path& executable, std::string& reason) const = 0;
    virtual Result<DeepOutcome> analyze(const std::filesystem::path& executable, const std::string& sha256, std::stop_token stop) = 0;
};

struct EvidenceFilter {
    std::optional<EvidenceArea> area;
};

class InspectionService {
public:
    explicit InspectionService(storage::Store& store, IDeepAnalyzer* deep = nullptr) : store_(store), deep_(deep) {}

    Result<InspectionResult> inspect(const GameId& game, const InspectOptions& options, std::stop_token stop = {});
    Result<std::optional<InspectionResult>> latest(const GameId& game);
    Result<std::vector<InspectionEvidence>> evidence(const InspectionId& id, const EvidenceFilter& filter = {});

    // Derived, evidence-linked summary (also embedded in the record's facts).
    static nlohmann::json summarize(const std::vector<InspectionEvidence>& evidence);

private:
    storage::Store& store_;
    IDeepAnalyzer* deep_;
};

}  // namespace ludoris::inspection
