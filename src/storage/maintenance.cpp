#include "maintenance.h"

#include "../platform/file_identity.h"
#include "../platform/qpc.h"
#include "../platform/sha256.h"
#include "../platform/text.h"
#include "../platform/uuid_gen.h"
#include "../platform/win_handle.h"

#include <windows.h>

#include <algorithm>

namespace ludoris::storage {

void to_json(nlohmann::json& j, const ArtifactIssue& i) {
    j = nlohmann::json{{"artifactId", i.artifactId}, {"relpath", i.relpath}, {"problem", i.problem}};
}
void to_json(nlohmann::json& j, const UsageReport& r) {
    nlohmann::json cats = nlohmann::json::object();
    for (const auto& [name, u] : r.categories) cats[name] = {{"files", u.files}, {"bytes", u.bytes}};
    j = nlohmann::json{{"categories", cats}, {"totalBytes", r.totalBytes}, {"games", r.games}, {"sessions", r.sessions},
                       {"hardwareSnapshots", r.hardwareSnapshots}};
}
void to_json(nlohmann::json& j, const PurgeReport& r) {
    j = nlohmann::json{{"scope", r.scope}, {"executed", r.executed}, {"files", r.files}, {"directories", r.directories},
                       {"bytes", r.bytes}, {"sessions", r.sessions}, {"games", r.games}};
}
void to_json(nlohmann::json& j, const RecoveryReport& r) {
    j = nlohmann::json{{"sessionsMarkedInterrupted", r.sessionsMarkedInterrupted},
                       {"orphanStagingDirsFound", r.orphanStagingDirsFound},
                       {"orphanStagingDirsRemoved", r.orphanStagingDirsRemoved},
                       {"orphanCommittedDirsFound", r.orphanCommittedDirsFound},
                       {"orphanCommittedDirsRemoved", r.orphanCommittedDirsRemoved},
                       {"artifactsMarkedMissing", r.artifactsMarkedMissing},
                       {"notes", r.notes}};
}
void to_json(nlohmann::json& j, const IntegrityReport& r) {
    j = nlohmann::json{{"ok", r.ok}, {"databaseIssues", r.databaseIssues}, {"artifactIssues", r.artifactIssues},
                       {"schemaVersion", r.schemaVersion}};
}

namespace {

UtcMicros now() { return UtcMicros(utcNowMicros()); }

const std::vector<CaptureState>& inFlightStates() {
    static const std::vector<CaptureState> s = {CaptureState::Preflight, CaptureState::Armed, CaptureState::Recording,
                                                CaptureState::Stopping, CaptureState::Finalizing};
    return s;
}

bool processAlive(std::int64_t pid, const std::optional<std::int64_t>& creationFiletime) {
    UniqueHandle h(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, static_cast<DWORD>(pid)));
    if (!h) return false;
    DWORD code = 0;
    if (!GetExitCodeProcess(h.get(), &code) || code != STILL_ACTIVE) return false;
    if (creationFiletime) {
        FILETIME c{}, e{}, k{}, u{};
        if (!GetProcessTimes(h.get(), &c, &e, &k, &u)) return false;
        const std::int64_t created = (static_cast<std::int64_t>(c.dwHighDateTime) << 32) | c.dwLowDateTime;
        if (created != *creationFiletime) return false;   // the PID was reused by another process
    }
    return true;
}

bool sessionOwnerAlive(const SessionRow& s) {
    return s.ownerPid && processAlive(*s.ownerPid, s.ownerCreationFiletime);
}

Result<RemovalCounts> measureDir(const DataRoot& root, Dir d) {
    LUDORIS_TRY(owned, root.resolve(root.dir(d)));
    return root.measure(owned.value());
}

Result<RemovalCounts> clearDir(const DataRoot& root, Dir d) {
    LUDORIS_TRY(owned, root.resolve(root.dir(d)));
    return root.clearDirectory(owned.value());
}

void add(PurgeReport& r, const RemovalCounts& c) {
    r.files += c.files + c.links;
    r.directories += c.directories;
    r.bytes += c.bytes;
}

bool isUuidName(const std::string& s) { return Uuid::parse(s).has_value(); }

Result<std::vector<std::string>> childDirNames(const DataRoot& root, Dir d) {
    std::vector<std::string> out;
    std::error_code ec;
    std::filesystem::directory_iterator it(root.dir(d), ec);
    if (ec) return out;
    for (const auto& e : it) {
        if (isReparsePoint(e.path())) continue;
        std::error_code e2;
        if (e.is_directory(e2)) out.push_back(pathToUtf8(e.path().filename()));
    }
    return out;
}

}  // namespace

// ---------------- ArtifactService ----------------

Result<ArtifactRow> ArtifactService::registerFile(const std::optional<SessionId>& session, const std::string& relpath,
                                                  ArtifactKind kind, ArtifactRetention retention, std::stop_token stop) {
    LUDORIS_TRY(owned, store_.root().resolveUtf8(relpath));
    std::error_code ec;
    if (!std::filesystem::is_regular_file(owned.value().path(), ec))
        return makeError(ErrorCode::NotFound, Subsystem::Storage, "The file to register was not found.", relpath);
    const auto size = std::filesystem::file_size(owned.value().path(), ec);
    if (ec) return makeError(ErrorCode::IoError, Subsystem::Storage, "The file could not be measured.", ec.message());
    LUDORIS_TRY(hash, sha256FileHex(owned.value().path(), stop));

    ArtifactRow row;
    row.id = newId<ArtifactTag>();
    row.sessionId = session;
    row.relpath = owned.value().relativeUtf8();
    row.kind = kind;
    row.byteSize = static_cast<std::int64_t>(size);
    row.sha256 = hash.value();
    row.retention = retention;
    row.createdUtc = now();
    row.status = ArtifactStatus::Present;
    auto g = store_.lock();
    LUDORIS_CHECK(artifacts::insert(g.db(), row));
    return row;
}

Result<std::vector<ArtifactIssue>> ArtifactService::verifyAll(std::stop_token stop) {
    std::vector<ArtifactRow> rows;
    {
        auto g = store_.lock();
        LUDORIS_TRY(all, artifacts::all(g.db()));
        rows = std::move(all).value();
    }
    std::vector<ArtifactIssue> issues;
    for (const auto& a : rows) {
        if (stop.stop_requested()) return makeError(ErrorCode::Canceled, Subsystem::Storage, "The check was canceled.");
        if (a.status == ArtifactStatus::Purged) continue;
        ArtifactIssue issue{a.id.toString(), a.relpath, {}};
        auto owned = store_.root().resolveUtf8(a.relpath);
        if (!owned) {
            issue.problem = "unreadable";
            issues.push_back(issue);
            continue;
        }
        std::error_code ec;
        if (!std::filesystem::is_regular_file(owned.value().path(), ec)) {
            issue.problem = "missing";
            issues.push_back(issue);
            continue;
        }
        const auto size = std::filesystem::file_size(owned.value().path(), ec);
        if (ec) {
            issue.problem = "unreadable";
            issues.push_back(issue);
            continue;
        }
        if (static_cast<std::int64_t>(size) != a.byteSize) {
            issue.problem = "size_mismatch";
            issues.push_back(issue);
            continue;
        }
        auto hash = sha256FileHex(owned.value().path(), stop);
        if (!hash) {
            if (hash.error().code == ErrorCode::Canceled) return hash.error();
            issue.problem = "unreadable";
            issues.push_back(issue);
        } else if (hash.value() != a.sha256) {
            issue.problem = "hash_mismatch";
            issues.push_back(issue);
        }
    }
    return issues;
}

// ---------------- MaintenanceService ----------------

Result<bool> MaintenanceService::captureActive() {
    auto g = store_.lock();
    LUDORIS_TRY(rows, sessions::withStates(g.db(), inFlightStates()));
    for (const auto& s : rows.value())
        if (sessionOwnerAlive(s)) return true;
    return false;
}

Result<UsageReport> MaintenanceService::usage() {
    UsageReport r;
    const struct {
        const char* name;
        Dir dir;
    } cats[] = {{"database", Dir::Db},   {"sessions_staging", Dir::SessionsStaging}, {"sessions_committed", Dir::SessionsCommitted},
                {"artwork", Dir::Artwork}, {"cache", Dir::Cache},                    {"logs", Dir::Logs},
                {"tmp", Dir::Tmp},       {"exports", Dir::Exports}};
    for (const auto& c : cats) {
        LUDORIS_TRY(m, measureDir(store_.root(), c.dir));
        r.categories[c.name] = DirUsage{m.value().files, m.value().bytes};
        r.totalBytes += m.value().bytes;
    }
    auto g = store_.lock();
    LUDORIS_TRY(games, g.db().scalarInt("SELECT COUNT(*) FROM games;"));
    LUDORIS_TRY(sess, g.db().scalarInt("SELECT COUNT(*) FROM sessions;"));
    LUDORIS_TRY(snaps, g.db().scalarInt("SELECT COUNT(*) FROM hardware_snapshots;"));
    r.games = games.value();
    r.sessions = sess.value();
    r.hardwareSnapshots = snaps.value();
    return r;
}

Result<PurgeReport> MaintenanceService::purge(PurgeScope scope, bool confirm) {
    PurgeReport report;
    report.scope = scope;
    report.executed = confirm;

    LUDORIS_TRY(active, captureActive());
    if (active.value())
        return makeError(ErrorCode::SessionConflict, Subsystem::Storage, "A capture is in progress, so nothing can be deleted right now.",
                         "purge refused while a capture is active", false, "Stop or discard the capture first.");

    const DataRoot& root = store_.root();
    OperationId opId;
    if (confirm) {
        auto g = store_.lock();
        LUDORIS_TRY(op, operations::begin(g.db(), std::string("purge:") + std::string(toString(scope)), now()));
        opId = op.value();
    }

    auto simpleDir = [&](Dir d) -> Status {
        LUDORIS_TRY(c, confirm ? clearDir(root, d) : measureDir(root, d));
        add(report, c.value());
        return Ok();
    };

    const bool wantSessions = scope == PurgeScope::Sessions || scope == PurgeScope::Everything;
    auto run = [&]() -> Status {
        switch (scope) {
            case PurgeScope::Cache: return simpleDir(Dir::Cache);
            case PurgeScope::Tmp: return simpleDir(Dir::Tmp);
            case PurgeScope::Logs: return simpleDir(Dir::Logs);
            case PurgeScope::Staging: return simpleDir(Dir::SessionsStaging);
            case PurgeScope::Exports: {
                LUDORIS_CHECK(simpleDir(Dir::Exports));
                if (confirm) {
                    auto g = store_.lock();
                    LUDORIS_TRY(st, g.db().prepare("DELETE FROM artifacts WHERE relpath LIKE 'exports/%';"));
                    LUDORIS_CHECK(st.value().run());
                }
                return Ok();
            }
            default: break;
        }
        // Sessions / Everything
        std::vector<SessionRow> all;
        {
            auto g = store_.lock();
            LUDORIS_TRY(rows, g.db().prepare("SELECT id FROM sessions ORDER BY id;"));
            std::vector<SessionId> ids;
            for (;;) {
                LUDORIS_TRY(row, rows.value().step());
                if (!row.value()) break;
                ids.push_back(*SessionId::parse(rows.value().text(0)));
            }
            report.sessions = static_cast<std::int64_t>(ids.size());
            if (confirm) {
                auto tx = Transaction::begin(g.db());
                if (!tx) return tx.error();
                std::vector<std::string> relpaths;
                for (const auto& id : ids) {
                    LUDORIS_TRY(paths, sessions::deleteWithDependents(g.db(), id));
                    for (auto& p : paths.value()) relpaths.push_back(std::move(p));
                }
                if (scope == PurgeScope::Everything) {
                    LUDORIS_TRY(gc, g.db().scalarInt("SELECT COUNT(*) FROM games;"));
                    report.games = gc.value();
                    LUDORIS_TRY(del, g.db().prepare("DELETE FROM games;"));
                    LUDORIS_CHECK(del.value().run());
                    LUDORIS_CHECK(snapshots::deleteUnreferenced(g.db()));
                }
                LUDORIS_CHECK(tx.value().commit());
                for (const auto& rel : relpaths) {
                    auto owned = root.resolveUtf8(rel);
                    if (!owned) return owned.error();
                    LUDORIS_TRY(c, root.removeFile(owned.value()));
                    add(report, c.value());
                }
            } else if (scope == PurgeScope::Everything) {
                LUDORIS_TRY(gc, g.db().scalarInt("SELECT COUNT(*) FROM games;"));
                report.games = gc.value();
            }
        }
        LUDORIS_CHECK(simpleDir(Dir::SessionsCommitted));
        LUDORIS_CHECK(simpleDir(Dir::SessionsStaging));
        if (scope == PurgeScope::Everything) {
            LUDORIS_CHECK(simpleDir(Dir::Artwork));
            LUDORIS_CHECK(simpleDir(Dir::Cache));
            LUDORIS_CHECK(simpleDir(Dir::Tmp));
            LUDORIS_CHECK(simpleDir(Dir::Exports));
            LUDORIS_CHECK(simpleDir(Dir::Logs));
        }
        return Ok();
    };
    (void)wantSessions;

    auto result = run();
    if (confirm) {
        auto g = store_.lock();
        (void)operations::finish(g.db(), opId, result.ok(), result.ok() ? std::nullopt : std::optional<Error>(result.error()),
                                 nlohmann::json(report), now());
    }
    if (!result) return result.error();
    return report;
}

Result<RecoveryReport> MaintenanceService::recoverOrphans(bool removeOrphanFiles) {
    RecoveryReport report;
    const DataRoot& root = store_.root();

    std::vector<std::pair<std::string, CaptureState>> known;   // session id -> state
    {
        auto g = store_.lock();
        auto tx = Transaction::begin(g.db());
        if (!tx) return tx.error();
        LUDORIS_TRY(inflight, sessions::withStates(g.db(), inFlightStates()));
        for (const auto& s : inflight.value()) {
            if (sessionOwnerAlive(s)) continue;
            LUDORIS_CHECK(sessions::setState(g.db(), s.id, CaptureState::Interrupted, StopReason::Forced, std::nullopt, now()));
            ++report.sessionsMarkedInterrupted;
        }
        LUDORIS_TRY(all, g.db().prepare("SELECT id, state FROM sessions;"));
        for (;;) {
            LUDORIS_TRY(row, all.value().step());
            if (!row.value()) break;
            known.emplace_back(all.value().text(0), parseEnum<CaptureState>(all.value().text(1)).value_or(CaptureState::Failed));
        }
        LUDORIS_TRY(arts, artifacts::all(g.db()));
        for (const auto& a : arts.value()) {
            if (a.status != ArtifactStatus::Present) continue;
            auto owned = root.resolveUtf8(a.relpath);
            std::error_code ec;
            if (!owned || !std::filesystem::is_regular_file(owned.value().path(), ec)) {
                LUDORIS_CHECK(artifacts::setStatus(g.db(), a.id, ArtifactStatus::Missing));
                ++report.artifactsMarkedMissing;
            }
        }
        LUDORIS_CHECK(tx.value().commit());
    }

    auto stateOf = [&](const std::string& id) -> std::optional<CaptureState> {
        for (const auto& k : known)
            if (k.first == id) return k.second;
        return std::nullopt;
    };

    LUDORIS_TRY(stagingNames, childDirNames(root, Dir::SessionsStaging));
    for (const auto& name : stagingNames.value()) {
        if (!isUuidName(name)) {
            report.notes.push_back("staging/" + name + " is not a session folder and was left alone");
            continue;
        }
        const auto st = stateOf(name);
        const bool keep = st && (*st == CaptureState::Interrupted || *st == CaptureState::Failed);   // data may support later review
        if (keep) continue;
        ++report.orphanStagingDirsFound;
        if (removeOrphanFiles) {
            LUDORIS_TRY(owned, root.resolveUtf8("sessions/staging/" + name));
            LUDORIS_CHECK(root.removeTree(owned.value()));
            ++report.orphanStagingDirsRemoved;
        }
    }
    LUDORIS_TRY(committedNames, childDirNames(root, Dir::SessionsCommitted));
    for (const auto& name : committedNames.value()) {
        if (!isUuidName(name)) {
            report.notes.push_back("committed/" + name + " is not a session folder and was left alone");
            continue;
        }
        if (stateOf(name)) continue;
        ++report.orphanCommittedDirsFound;
        if (removeOrphanFiles) {
            LUDORIS_TRY(owned, root.resolveUtf8("sessions/committed/" + name));
            LUDORIS_CHECK(root.removeTree(owned.value()));
            ++report.orphanCommittedDirsRemoved;
        }
    }
    return report;
}

Result<IntegrityReport> MaintenanceService::checkIntegrity(std::stop_token stop) {
    IntegrityReport r;
    r.schemaVersion = store_.schemaVersion();
    {
        auto g = store_.lock();
        {
            LUDORIS_TRY(st, g.db().prepare("PRAGMA integrity_check;"));
            for (;;) {
                LUDORIS_TRY(row, st.value().step());
                if (!row.value()) break;
                const std::string line = st.value().text(0);
                if (line != "ok") r.databaseIssues.push_back("integrity_check: " + line);
            }
        }
        {
            LUDORIS_TRY(st, g.db().prepare("PRAGMA foreign_key_check;"));
            for (;;) {
                LUDORIS_TRY(row, st.value().step());
                if (!row.value()) break;
                r.databaseIssues.push_back("foreign_key_check: table=" + st.value().text(0) + " rowid=" +
                                           std::to_string(st.value().i64(1)) + " parent=" + st.value().text(2));
            }
        }
    }
    ArtifactService arts(store_);
    LUDORIS_TRY(issues, arts.verifyAll(stop));
    r.artifactIssues = std::move(issues).value();
    r.ok = r.databaseIssues.empty() && r.artifactIssues.empty();
    return r;
}

}  // namespace ludoris::storage
