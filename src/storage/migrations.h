#pragma once
#include "sqlite.h"

#include <string>
#include <string_view>
#include <vector>

namespace ludoris::storage {

struct Migration {
    int version = 0;
    std::string name;
    std::string sql;   // one or more statements, applied in a single transaction
};

// The migrations this build knows, in ascending version order (versions are contiguous starting at 1).
const std::vector<Migration>& builtInMigrations();
int latestSchemaVersion();

std::string migrationChecksum(const Migration& m);   // SHA-256 hex of the SQL text

struct MigrationReport {
    int fromVersion = 0;
    int toVersion = 0;
    std::vector<int> applied;
};

// Applies pending migrations, each in its own transaction (rolled back on failure).
//  - schema newer than `list` knows            -> schema_newer_than_app (nothing touched)
//  - an applied migration's checksum differs   -> integrity_error
//  - a migration fails                         -> migration_failed (earlier ones stay applied)
Result<MigrationReport> migrate(Connection& conn, const std::vector<Migration>& list);

// Current applied schema version (0 for a database with no migrations).
Result<int> currentSchemaVersion(Connection& conn);

}  // namespace ludoris::storage
