#pragma once
// Store: the data root plus one SQLite connection guarded by a mutex (short single-writer transactions).
#include "data_root.h"
#include "migrations.h"
#include "sqlite.h"

#include <memory>
#include <mutex>

namespace ludoris::storage {

enum class OpenMode {
    ReadWrite,      // creates and migrates as needed
    ReadOnlyExisting // opens an existing, current-schema database for reading only
};

class Store {
public:
    static Result<std::unique_ptr<Store>> open(const std::filesystem::path& dataDirOverride, OpenMode mode = OpenMode::ReadWrite);
    // Test hook: open with a custom migration list (e.g. an injected failing migration).
    static Result<std::unique_ptr<Store>> openWith(DataRoot root, const std::vector<Migration>& migrations, OpenMode mode = OpenMode::ReadWrite);

    const DataRoot& root() const { return root_; }
    bool readOnly() const { return conn_->readOnly(); }
    int schemaVersion() const { return schemaVersion_; }

    // Holds the store mutex for its lifetime; db() is the connection. Never hold across user interaction.
    class Guard {
    public:
        explicit Guard(Store& s) : lock_(s.mutex_), conn_(s.conn_.get()) {}
        Connection& db() const { return *conn_; }
    private:
        std::unique_lock<std::mutex> lock_;
        Connection* conn_;
    };
    Guard lock() { return Guard(*this); }

private:
    Store(DataRoot root, std::unique_ptr<Connection> conn) : root_(std::move(root)), conn_(std::move(conn)) {}
    DataRoot root_;
    std::unique_ptr<Connection> conn_;
    std::mutex mutex_;
    int schemaVersion_ = 0;
};

}  // namespace ludoris::storage
