#include "sqlite.h"

#include "packed.h"

#include "../platform/text.h"

namespace ludoris::storage {

Error mapSqliteError(sqlite3* db, int rc, std::string_view context) {
    const int primary = rc & 0xFF;
    std::string detail = std::string(context) + ": sqlite rc=" + std::to_string(rc);
    if (db) {
        detail += " (";
        detail += sqlite3_errmsg(db);
        detail += ")";
    } else {
        detail += " (";
        detail += sqlite3_errstr(rc);
        detail += ")";
    }
    switch (primary) {
        case SQLITE_FULL:
            return makeError(ErrorCode::DiskFull, Subsystem::Storage, "The disk or the data store is full.", detail, false,
                             "Free some disk space and try again.");
        case SQLITE_BUSY:
        case SQLITE_LOCKED:
            return makeError(ErrorCode::StoreBusy, Subsystem::Storage, "The data store is busy.", detail, true,
                             "Close other Ludoris windows or commands that are using the same data folder and retry.");
        case SQLITE_READONLY:
        case SQLITE_PERM:
        case SQLITE_AUTH:
            return makeError(ErrorCode::Denied, Subsystem::Storage, "The data store is read-only or not writable.", detail,
                             false, "Make the Ludoris data folder and database file writable.");
        case SQLITE_CANTOPEN:
            return makeError(ErrorCode::IoError, Subsystem::Storage, "The data store could not be opened.", detail);
        case SQLITE_CORRUPT:
        case SQLITE_NOTADB:
            return makeError(ErrorCode::IntegrityError, Subsystem::Storage, "The data store file is damaged.", detail, false,
                             "Run 'maintenance check', or restore the database from a backup.");
        case SQLITE_CONSTRAINT: {
            const bool unique = rc == SQLITE_CONSTRAINT_UNIQUE || rc == SQLITE_CONSTRAINT_PRIMARYKEY;
            return makeError(unique ? ErrorCode::AlreadyExists : ErrorCode::ValidationFailed, Subsystem::Storage,
                             unique ? "That record already exists." : "The record violates a data rule.", detail);
        }
        case SQLITE_IOERR:
            return makeError(ErrorCode::IoError, Subsystem::Storage, "The data store could not be read or written.", detail, true);
        case SQLITE_NOMEM:
            return makeError(ErrorCode::Internal, Subsystem::Storage, "Out of memory while using the data store.", detail);
        default:
            return makeError(ErrorCode::Internal, Subsystem::Storage, "The data store reported an unexpected error.", detail);
    }
}

// ---- Statement ----

Statement::Statement(Statement&& other) noexcept
    : conn_(other.conn_), stmt_(other.stmt_), entry_(other.entry_), bindRc_(other.bindRc_) {
    other.conn_ = nullptr;
    other.stmt_ = nullptr;
    other.entry_ = nullptr;
}

Statement& Statement::operator=(Statement&& other) noexcept {
    if (this != &other) {
        release();
        conn_ = other.conn_;
        stmt_ = other.stmt_;
        entry_ = other.entry_;
        bindRc_ = other.bindRc_;
        other.conn_ = nullptr;
        other.stmt_ = nullptr;
        other.entry_ = nullptr;
    }
    return *this;
}

Statement::~Statement() { release(); }

void Statement::release() {
    if (!stmt_) return;
    if (entry_) {
        sqlite3_reset(stmt_);
        sqlite3_clear_bindings(stmt_);
        entry_->inUse = false;
    } else {
        sqlite3_finalize(stmt_);
    }
    stmt_ = nullptr;
    entry_ = nullptr;
}

Statement& Statement::bindNull(int index) {
    const int rc = sqlite3_bind_null(stmt_, index);
    if (rc != SQLITE_OK && bindRc_ == SQLITE_OK) bindRc_ = rc;
    return *this;
}
Statement& Statement::bindInt(int index, std::int64_t v) {
    const int rc = sqlite3_bind_int64(stmt_, index, v);
    if (rc != SQLITE_OK && bindRc_ == SQLITE_OK) bindRc_ = rc;
    return *this;
}
Statement& Statement::bindDouble(int index, double v) {
    const int rc = sqlite3_bind_double(stmt_, index, v);
    if (rc != SQLITE_OK && bindRc_ == SQLITE_OK) bindRc_ = rc;
    return *this;
}
Statement& Statement::bindText(int index, std::string_view v) {
    const int rc = sqlite3_bind_text64(stmt_, index, v.data(), static_cast<sqlite3_uint64>(v.size()), SQLITE_TRANSIENT, SQLITE_UTF8);
    if (rc != SQLITE_OK && bindRc_ == SQLITE_OK) bindRc_ = rc;
    return *this;
}

Result<bool> Statement::step() {
    if (bindRc_ != SQLITE_OK) return conn_->error(bindRc_, "bind");
    const int rc = sqlite3_step(stmt_);
    if (rc == SQLITE_ROW) return true;
    if (rc == SQLITE_DONE) return false;
    return conn_->error(rc, "step");
}

Status Statement::run() {
    for (;;) {
        LUDORIS_TRY(more, step());
        if (!more.value()) return Ok();
    }
}

Status Statement::reset() {
    sqlite3_reset(stmt_);
    sqlite3_clear_bindings(stmt_);
    bindRc_ = SQLITE_OK;
    return Ok();
}

bool Statement::isNull(int col) const { return sqlite3_column_type(stmt_, col) == SQLITE_NULL; }
std::int64_t Statement::i64(int col) const { return sqlite3_column_int64(stmt_, col); }
double Statement::f64(int col) const { return sqlite3_column_double(stmt_, col); }
std::string Statement::text(int col) const {
    const auto* p = reinterpret_cast<const char*>(sqlite3_column_text(stmt_, col));
    const int n = sqlite3_column_bytes(stmt_, col);
    return p ? std::string(p, static_cast<std::size_t>(n)) : std::string();
}
std::optional<std::int64_t> Statement::optI64(int col) const {
    if (isNull(col)) return std::nullopt;
    return i64(col);
}
std::optional<double> Statement::optF64(int col) const {
    if (isNull(col)) return std::nullopt;
    return f64(col);
}
std::optional<std::string> Statement::optText(int col) const {
    if (isNull(col)) return std::nullopt;
    return text(col);
}
int Statement::columnCount() const { return sqlite3_column_count(stmt_); }

// ---- Connection ----

Result<std::unique_ptr<Connection>> Connection::open(const std::filesystem::path& file, const OpenOptions& options) {
    std::unique_ptr<Connection> conn(new Connection());
    conn->file_ = file;
    const std::string utf8 = toUtf8(file.native());
    int flags = SQLITE_OPEN_READWRITE | SQLITE_OPEN_FULLMUTEX | SQLITE_OPEN_EXRESCODE;
    if (options.createIfMissing) flags |= SQLITE_OPEN_CREATE;
    const int rc = sqlite3_open_v2(utf8.c_str(), &conn->db_, flags, nullptr);
    if (rc != SQLITE_OK) {
        Error e = mapSqliteError(conn->db_, rc, "open");
        if (conn->db_) sqlite3_close_v2(conn->db_);
        conn->db_ = nullptr;
        return e;
    }
    LUDORIS_CHECK(conn->configure(options));
    return conn;
}

Status Connection::configure(const OpenOptions& options) {
    sqlite3_extended_result_codes(db_, 1);
    readOnly_ = sqlite3_db_readonly(db_, "main") == 1;
    if (readOnly_ && options.requireWritable)
        return makeError(ErrorCode::Denied, Subsystem::Storage, "The data store file is read-only.",
                         "sqlite3_db_readonly(main) == 1", false, "Make the database file writable.");
    sqlite3_busy_timeout(db_, 5000);
    LUDORIS_CHECK(exec("PRAGMA foreign_keys=ON;"));
    if (!readOnly_) {
        LUDORIS_TRY(mode, scalarText("PRAGMA journal_mode=WAL;"));
        if (mode.value() != "wal")
            return makeError(ErrorCode::Unsupported, Subsystem::Storage,
                             "The data folder does not support the required database journal mode.",
                             "journal_mode returned '" + mode.value() + "'", false,
                             "Use a data folder on a local NTFS volume.");
        LUDORIS_CHECK(exec("PRAGMA synchronous=FULL;"));
        // The write-ahead log grows with a long recording; give the space back once it has been copied into the file.
        LUDORIS_CHECK(exec("PRAGMA journal_size_limit=67108864;"));
    }
    if (const int rc = packed::registerTables(db_); rc != SQLITE_OK) return error(rc, "register packed tables");
    LUDORIS_TRY(fk, scalarInt("PRAGMA foreign_keys;"));
    if (fk.value() != 1)
        return makeError(ErrorCode::Internal, Subsystem::Storage, "Foreign key enforcement could not be enabled.");
    return Ok();
}

Connection::~Connection() {
    cache_.clear();  // entries finalize below
    if (db_) {
        sqlite3_stmt* s = nullptr;
        while ((s = sqlite3_next_stmt(db_, nullptr)) != nullptr) sqlite3_finalize(s);
        sqlite3_close_v2(db_);
    }
}

Result<Statement> Connection::prepare(std::string_view sql) {
    std::string key(sql);
    auto it = cache_.find(key);
    if (it != cache_.end() && !it->second->inUse) {
        it->second->inUse = true;
        return Statement(this, it->second->stmt, it->second.get());
    }
    sqlite3_stmt* stmt = nullptr;
    const int rc = sqlite3_prepare_v3(db_, sql.data(), static_cast<int>(sql.size()), SQLITE_PREPARE_PERSISTENT, &stmt, nullptr);
    if (rc != SQLITE_OK) return error(rc, "prepare");
    if (!stmt) return makeError(ErrorCode::Internal, Subsystem::Storage, "An empty SQL statement was prepared.");
    if (it == cache_.end() && cache_.size() < 256) {
        auto entry = std::make_unique<Statement::CacheEntry>();
        entry->stmt = stmt;
        entry->inUse = true;
        auto* raw = entry.get();
        cache_.emplace(std::move(key), std::move(entry));
        return Statement(this, stmt, raw);
    }
    return Statement(this, stmt, nullptr);  // uncached (in use by an outer caller, or the cache is full)
}

Status Connection::exec(std::string_view script) {
    std::string s(script);
    char* msg = nullptr;
    const int rc = sqlite3_exec(db_, s.c_str(), nullptr, nullptr, &msg);
    if (msg) sqlite3_free(msg);
    if (rc != SQLITE_OK) return error(rc, "exec");
    return Ok();
}

Result<std::int64_t> Connection::scalarInt(std::string_view sql) {
    LUDORIS_TRY(st, prepare(sql));
    LUDORIS_TRY(row, st.value().step());
    if (!row.value()) return makeError(ErrorCode::Internal, Subsystem::Storage, "A scalar query returned no rows.", std::string(sql));
    return st.value().i64(0);
}

Result<std::string> Connection::scalarText(std::string_view sql) {
    LUDORIS_TRY(st, prepare(sql));
    LUDORIS_TRY(row, st.value().step());
    if (!row.value()) return makeError(ErrorCode::Internal, Subsystem::Storage, "A scalar query returned no rows.", std::string(sql));
    return st.value().text(0);
}

std::int64_t Connection::changes() const { return sqlite3_changes64(db_); }
std::int64_t Connection::lastInsertRowid() const { return sqlite3_last_insert_rowid(db_); }
bool Connection::inTransaction() const { return sqlite3_get_autocommit(db_) == 0; }

// ---- Transaction ----

Result<Transaction> Transaction::begin(Connection& conn) {
    LUDORIS_CHECK(conn.exec("BEGIN IMMEDIATE;"));
    return Transaction(conn);
}

Status Transaction::commit() {
    if (!active_) return makeError(ErrorCode::InvalidState, Subsystem::Storage, "The transaction is not active.");
    auto st = conn_->exec("COMMIT;");
    if (!st) {
        rollback();
        return st;
    }
    active_ = false;
    return Ok();
}

void Transaction::rollback() {
    if (!active_) return;
    if (conn_->inTransaction()) (void)conn_->exec("ROLLBACK;");
    active_ = false;
}

Transaction::~Transaction() { rollback(); }

}  // namespace ludoris::storage
