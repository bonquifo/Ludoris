#include "store.h"

#include "../platform/log.h"

namespace ludoris::storage {

Result<std::unique_ptr<Store>> Store::open(const std::filesystem::path& dataDirOverride, OpenMode mode) {
    auto root = DataRoot::open(dataDirOverride, mode == OpenMode::ReadWrite);
    if (!root) return root.error();
    return openWith(std::move(root).value(), builtInMigrations(), mode);
}

Result<std::unique_ptr<Store>> Store::openWith(DataRoot root, const std::vector<Migration>& migrations, OpenMode mode) {
    if (mode == OpenMode::ReadWrite) (void)Logger::instance().open(root.dir(Dir::Logs));
    OpenOptions options;
    options.createIfMissing = mode == OpenMode::ReadWrite;
    options.requireWritable = mode == OpenMode::ReadWrite;
    auto conn = Connection::open(root.dbFile(), options);
    if (!conn) return conn.error();
    const int latest = migrations.empty() ? 0 : migrations.back().version;
    std::unique_ptr<Store> store(new Store(std::move(root), std::move(conn).value()));
    Connection& db = *store->conn_;
    if (mode == OpenMode::ReadWrite && !db.readOnly()) {
        auto report = migrate(db, migrations);
        if (!report) return report.error();
        store->schemaVersion_ = report.value().toVersion;
        if (!report.value().applied.empty())
            logInfo("storage", "migrated data store from schema " + std::to_string(report.value().fromVersion) + " to " +
                                   std::to_string(report.value().toVersion));
    } else {
        auto v = currentSchemaVersion(db);
        if (!v) return v.error();
        store->schemaVersion_ = v.value();
        if (v.value() > latest)
            return makeError(ErrorCode::SchemaNewerThanApp, Subsystem::Storage, "This data store was created by a newer version of Ludoris.",
                             "schema " + std::to_string(v.value()) + " > " + std::to_string(latest), false, "Update Ludoris.");
        if (v.value() < latest)
            return makeError(ErrorCode::Denied, Subsystem::Storage, "The data store is read-only and needs an update first.",
                             "schema " + std::to_string(v.value()) + " < " + std::to_string(latest));
    }
    return store;
}

}  // namespace ludoris::storage
