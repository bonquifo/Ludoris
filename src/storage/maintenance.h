#pragma once
// Artifact registry and MaintenanceService (usage, purge, check, recover). Everything that touches files goes
// through DataRoot/OwnedPath; nothing outside the Ludoris data folder is ever read for deletion or deleted.
#include "repositories.h"
#include "store.h"

#include <map>
#include <stop_token>
#include <string>
#include <vector>

namespace ludoris {

enum class PurgeScope { Cache, Tmp, Logs, Staging, Exports, Sessions, Everything };
LUDORIS_ENUM(PurgeScope, {PurgeScope::Cache, "cache"}, {PurgeScope::Tmp, "tmp"}, {PurgeScope::Logs, "logs"},
             {PurgeScope::Staging, "staging"}, {PurgeScope::Exports, "exports"}, {PurgeScope::Sessions, "sessions"},
             {PurgeScope::Everything, "everything"})

}  // namespace ludoris

namespace ludoris::storage {

// ---- artifact registry ----
struct ArtifactIssue {
    std::string artifactId;
    std::string relpath;
    std::string problem;   // missing | size_mismatch | hash_mismatch | unreadable
};
void to_json(nlohmann::json& j, const ArtifactIssue& i);

class ArtifactService {
public:
    explicit ArtifactService(Store& store) : store_(store) {}
    // Registers an existing owned file: measures size, computes SHA-256, inserts the row.
    Result<ArtifactRow> registerFile(const std::optional<SessionId>& session, const std::string& relpath, ArtifactKind kind,
                                     ArtifactRetention retention, std::stop_token stop = {});
    Result<std::vector<ArtifactIssue>> verifyAll(std::stop_token stop = {});
private:
    Store& store_;
};

// ---- maintenance ----
struct DirUsage {
    std::int64_t files = 0;
    std::int64_t bytes = 0;
};
struct UsageReport {
    std::map<std::string, DirUsage> categories;   // database, sessions_staging, sessions_committed, artwork, cache, logs, tmp, exports
    std::int64_t totalBytes = 0;
    std::int64_t games = 0;
    std::int64_t sessions = 0;
    std::int64_t hardwareSnapshots = 0;
};
void to_json(nlohmann::json& j, const UsageReport& r);


struct PurgeReport {
    PurgeScope scope = PurgeScope::Cache;
    bool executed = false;         // false = dry run (confirm was not given); counts are what WOULD be deleted
    std::int64_t files = 0;
    std::int64_t directories = 0;
    std::int64_t bytes = 0;
    std::int64_t sessions = 0;
    std::int64_t games = 0;
};
void to_json(nlohmann::json& j, const PurgeReport& r);

struct RecoveryReport {
    std::int64_t sessionsMarkedInterrupted = 0;
    std::int64_t orphanStagingDirsRemoved = 0;
    std::int64_t orphanStagingDirsFound = 0;
    std::int64_t orphanCommittedDirsFound = 0;
    std::int64_t orphanCommittedDirsRemoved = 0;
    std::int64_t artifactsMarkedMissing = 0;
    std::vector<std::string> notes;
};
void to_json(nlohmann::json& j, const RecoveryReport& r);

struct IntegrityReport {
    bool ok = true;
    std::vector<std::string> databaseIssues;      // PRAGMA integrity_check / foreign_key_check output
    std::vector<ArtifactIssue> artifactIssues;
    int schemaVersion = 0;
};
void to_json(nlohmann::json& j, const IntegrityReport& r);

class MaintenanceService {
public:
    explicit MaintenanceService(Store& store) : store_(store) {}

    Result<UsageReport> usage();
    // confirm=false returns a dry-run report. Refused (session_conflict) while a capture is active.
    Result<PurgeReport> purge(PurgeScope scope, bool confirm);
    // Marks stale in-flight sessions interrupted (never "completed"), handles orphan files.
    Result<RecoveryReport> recoverOrphans(bool removeOrphanFiles);
    Result<IntegrityReport> checkIntegrity(std::stop_token stop = {});

    // True when a session in an in-flight state is owned by a live process.
    Result<bool> captureActive();

private:
    Store& store_;
};

}  // namespace ludoris::storage
