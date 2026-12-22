#pragma once
// Thin RAII layer over SQLite: Connection (pragmas, statement cache), Statement (typed binds/columns), Transaction.
#include "../domain/result.h"

#include <sqlite3.h>

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_map>

namespace ludoris::storage {

// Maps a SQLite result code to a structured Error (SQLITE_FULL -> disk_full, BUSY -> store_busy, ...).
Error mapSqliteError(sqlite3* db, int rc, std::string_view context);

class Connection;

namespace detail {
template <class T>
struct IsOptional : std::false_type {};
template <class T>
struct IsOptional<std::optional<T>> : std::true_type {};
}  // namespace detail

class Statement {
public:
    Statement(Statement&& other) noexcept;
    Statement& operator=(Statement&& other) noexcept;
    Statement(const Statement&) = delete;
    Statement& operator=(const Statement&) = delete;
    ~Statement();

    // 1-based parameter index. A failed bind is remembered and reported by the next step().
    template <class T>
    Statement& bind(int index, const T& v) {
        if constexpr (detail::IsOptional<T>::value) {
            if (v.has_value()) return bind(index, *v);
            return bindNull(index);
        } else if constexpr (std::is_same_v<T, std::nullptr_t>) {
            return bindNull(index);
        } else if constexpr (std::is_same_v<T, bool>) {
            return bindInt(index, v ? 1 : 0);
        } else if constexpr (std::is_integral_v<T> || std::is_enum_v<T>) {
            return bindInt(index, static_cast<std::int64_t>(v));
        } else if constexpr (std::is_floating_point_v<T>) {
            return bindDouble(index, static_cast<double>(v));
        } else {
            return bindText(index, std::string_view(v));
        }
    }
    Statement& bindNull(int index);
    Statement& bindInt(int index, std::int64_t v);
    Statement& bindDouble(int index, double v);
    Statement& bindText(int index, std::string_view v);

    // Returns true when a row is available, false when the statement is done.
    Result<bool> step();
    // Steps to completion, discarding rows (for INSERT/UPDATE/DELETE).
    Status run();
    Status reset();

    bool isNull(int col) const;
    std::int64_t i64(int col) const;
    double f64(int col) const;
    std::string text(int col) const;
    std::optional<std::int64_t> optI64(int col) const;
    std::optional<double> optF64(int col) const;
    std::optional<std::string> optText(int col) const;
    int columnCount() const;

private:
    friend class Connection;
    struct CacheEntry;
    Statement(Connection* conn, sqlite3_stmt* stmt, CacheEntry* entry) : conn_(conn), stmt_(stmt), entry_(entry) {}
    void release();

    Connection* conn_ = nullptr;
    sqlite3_stmt* stmt_ = nullptr;
    CacheEntry* entry_ = nullptr;  // null = uncached, finalize on release
    int bindRc_ = SQLITE_OK;
};

struct OpenOptions {
    bool createIfMissing = true;
    bool requireWritable = true;   // false: a read-only file is accepted and opened read-only
};

class Connection {
public:
    static Result<std::unique_ptr<Connection>> open(const std::filesystem::path& file, const OpenOptions& options = {});
    Connection(const Connection&) = delete;
    Connection& operator=(const Connection&) = delete;
    ~Connection();

    Result<Statement> prepare(std::string_view sql);
    Status exec(std::string_view script);  // one or more statements, no results
    Result<std::int64_t> scalarInt(std::string_view sql);
    Result<std::string> scalarText(std::string_view sql);

    std::int64_t changes() const;
    std::int64_t lastInsertRowid() const;
    bool readOnly() const { return readOnly_; }
    bool inTransaction() const;
    sqlite3* handle() const { return db_; }
    const std::filesystem::path& file() const { return file_; }
    Error error(int rc, std::string_view context) const { return mapSqliteError(db_, rc, context); }

private:
    friend class Statement;
    Connection() = default;
    Status configure(const OpenOptions& options);

    sqlite3* db_ = nullptr;
    std::filesystem::path file_;
    bool readOnly_ = false;
    std::unordered_map<std::string, std::unique_ptr<Statement::CacheEntry>> cache_;
};

struct Statement::CacheEntry {
    sqlite3_stmt* stmt = nullptr;
    bool inUse = false;
};

// BEGIN IMMEDIATE ... COMMIT. Rolls back in the destructor unless committed.
class Transaction {
public:
    static Result<Transaction> begin(Connection& conn);
    Transaction(Transaction&& other) noexcept : conn_(other.conn_), active_(other.active_) { other.active_ = false; }
    Transaction& operator=(Transaction&&) = delete;
    Transaction(const Transaction&) = delete;
    ~Transaction();

    Status commit();
    void rollback();

private:
    explicit Transaction(Connection& conn) : conn_(&conn), active_(true) {}
    Connection* conn_;
    bool active_;
};

}  // namespace ludoris::storage
