#include "migrations.h"

#include "../platform/qpc.h"
#include "../platform/sha256.h"

namespace ludoris::storage {

namespace migrations_sql {
extern const char* const kInitial0001;
extern const char* const kEstimateRoles0002;
extern const char* const kInsight0003;
extern const char* const kSettingsSource0004;
extern const char* const kGamePage0005;
extern const char* const kFrameExtras0006;
extern const char* const kDlssUltraQuality0007;
extern const char* const kPackedRows0008;
}

const std::vector<Migration>& builtInMigrations() {
    static const std::vector<Migration> list = {
        Migration{1, "initial", migrations_sql::kInitial0001},
        Migration{2, "estimate_roles", migrations_sql::kEstimateRoles0002},
        Migration{3, "insight", migrations_sql::kInsight0003},
        Migration{4, "settings_source", migrations_sql::kSettingsSource0004},
        Migration{5, "game_page", migrations_sql::kGamePage0005},
        Migration{6, "frame_extras", migrations_sql::kFrameExtras0006},
        Migration{7, "dlss_ultra_quality", migrations_sql::kDlssUltraQuality0007},
        Migration{8, "packed_rows", migrations_sql::kPackedRows0008},
    };
    return list;
}

int latestSchemaVersion() { return builtInMigrations().back().version; }

std::string migrationChecksum(const Migration& m) {
    auto h = sha256Hex(m.sql);
    return h ? h.value() : std::string();
}

namespace {
constexpr const char* kCreateMigrationsTable =
    "CREATE TABLE IF NOT EXISTS schema_migrations ("
    " version INTEGER PRIMARY KEY CHECK(version > 0),"
    " name TEXT NOT NULL,"
    " applied_utc INTEGER NOT NULL,"
    " checksum TEXT NOT NULL CHECK(length(checksum) = 64));";
}

Result<int> currentSchemaVersion(Connection& conn) {
    LUDORIS_TRY(exists, conn.scalarInt("SELECT COUNT(*) FROM sqlite_master WHERE type='table' AND name='schema_migrations';"));
    if (exists.value() == 0) return 0;
    LUDORIS_TRY(v, conn.scalarInt("SELECT COALESCE(MAX(version), 0) FROM schema_migrations;"));
    return static_cast<int>(v.value());
}

Result<MigrationReport> migrate(Connection& conn, const std::vector<Migration>& list) {
    if (conn.readOnly())
        return makeError(ErrorCode::Denied, Subsystem::Storage, "The data store is read-only, so it cannot be updated.");
    LUDORIS_CHECK(conn.exec(kCreateMigrationsTable));
    LUDORIS_TRY(current, currentSchemaVersion(conn));
    const int latest = list.empty() ? 0 : list.back().version;
    if (current.value() > latest)
        return makeError(ErrorCode::SchemaNewerThanApp, Subsystem::Storage,
                         "This data store was created by a newer version of Ludoris.",
                         "database schema " + std::to_string(current.value()) + " > supported " + std::to_string(latest),
                         false, "Update Ludoris, or use a different data folder.");

    // Verify already-applied migrations still match this build's definitions.
    {
        LUDORIS_TRY(st, conn.prepare("SELECT version, checksum FROM schema_migrations ORDER BY version;"));
        for (;;) {
            LUDORIS_TRY(row, st.value().step());
            if (!row.value()) break;
            const int v = static_cast<int>(st.value().i64(0));
            const std::string stored = st.value().text(1);
            for (const auto& m : list) {
                if (m.version == v && migrationChecksum(m) != stored)
                    return makeError(ErrorCode::IntegrityError, Subsystem::Storage,
                                     "The data store's history does not match this version of Ludoris.",
                                     "migration " + std::to_string(v) + " checksum differs");
            }
        }
    }

    MigrationReport report;
    report.fromVersion = current.value();
    report.toVersion = current.value();
    for (const auto& m : list) {
        if (m.version <= current.value()) continue;
        if (m.version != report.toVersion + 1)
            return makeError(ErrorCode::Internal, Subsystem::Storage, "The migration list has a gap.",
                             "expected " + std::to_string(report.toVersion + 1) + " got " + std::to_string(m.version));
        auto tx = Transaction::begin(conn);
        if (!tx) return tx.error();
        auto ran = conn.exec(m.sql);
        if (!ran)
            return makeError(ErrorCode::MigrationFailed, Subsystem::Storage, "Updating the data store failed; no changes were kept for this step.",
                             "migration " + std::to_string(m.version) + " (" + m.name + "): " + ran.error().technicalDetail);
        LUDORIS_TRY(ins, conn.prepare("INSERT INTO schema_migrations(version, name, applied_utc, checksum) VALUES(?,?,?,?);"));
        ins.value().bind(1, m.version).bind(2, m.name).bind(3, utcNowMicros()).bind(4, migrationChecksum(m));
        auto insRun = ins.value().run();
        if (!insRun) return makeError(ErrorCode::MigrationFailed, Subsystem::Storage, "Recording the data store update failed.", insRun.error().technicalDetail);
        LUDORIS_CHECK(tx.value().commit());
        report.applied.push_back(m.version);
        report.toVersion = m.version;
    }
    return report;
}

}  // namespace ludoris::storage
