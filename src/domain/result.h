#pragma once
// Result<T> with a structured Error (code, subsystem, user message, technical detail, retryability).
#include "enum_traits.h"

#include <cassert>
#include <string>
#include <utility>
#include <variant>

namespace ludoris {

enum class Subsystem { Domain, Platform, Storage, Inventory, Inspection, Capture, Analysis, Application, Cli, Ui };
LUDORIS_ENUM(Subsystem, {Subsystem::Domain, "domain"}, {Subsystem::Platform, "platform"},
             {Subsystem::Storage, "storage"}, {Subsystem::Inventory, "inventory"},
             {Subsystem::Inspection, "inspection"}, {Subsystem::Capture, "capture"},
             {Subsystem::Analysis, "analysis"}, {Subsystem::Application, "application"},
             {Subsystem::Cli, "cli"}, {Subsystem::Ui, "ui"})

// Stable, documented error codes (see docs/cli.md). Never renumber or rename.
enum class ErrorCode {
    InvalidArgument,
    ValidationFailed,
    NotFound,
    AlreadyExists,
    Unsupported,
    Denied,
    Unavailable,
    IoError,
    DiskFull,
    Canceled,
    Internal,
    StoreBusy,
    SchemaNewerThanApp,
    MigrationFailed,
    ParseError,
    UnsupportedFormat,
    LimitExceeded,
    SchemaMismatch,
    RightsDenied,
    SessionConflict,
    ProviderFailure,
    Overflow,
    Ambiguous,
    Timeout,
    IntegrityError,
    BuildChanged,
    PathUnsafe,
    InvalidState,
    Deferred,
};
LUDORIS_ENUM(ErrorCode, {ErrorCode::InvalidArgument, "invalid_argument"},
             {ErrorCode::ValidationFailed, "validation_failed"}, {ErrorCode::NotFound, "not_found"},
             {ErrorCode::AlreadyExists, "already_exists"}, {ErrorCode::Unsupported, "unsupported"},
             {ErrorCode::Denied, "denied"}, {ErrorCode::Unavailable, "unavailable"},
             {ErrorCode::IoError, "io_error"}, {ErrorCode::DiskFull, "disk_full"},
             {ErrorCode::Canceled, "canceled"}, {ErrorCode::Internal, "internal"},
             {ErrorCode::StoreBusy, "store_busy"}, {ErrorCode::SchemaNewerThanApp, "schema_newer_than_app"},
             {ErrorCode::MigrationFailed, "migration_failed"}, {ErrorCode::ParseError, "parse_error"},
             {ErrorCode::UnsupportedFormat, "unsupported_format"}, {ErrorCode::LimitExceeded, "limit_exceeded"},
             {ErrorCode::SchemaMismatch, "schema_mismatch"}, {ErrorCode::RightsDenied, "rights_denied"},
             {ErrorCode::SessionConflict, "session_conflict"}, {ErrorCode::ProviderFailure, "provider_failure"},
             {ErrorCode::Overflow, "overflow"}, {ErrorCode::Ambiguous, "ambiguous"},
             {ErrorCode::Timeout, "timeout"}, {ErrorCode::IntegrityError, "integrity_error"},
             {ErrorCode::BuildChanged, "build_changed"}, {ErrorCode::PathUnsafe, "path_unsafe"},
             {ErrorCode::InvalidState, "invalid_state"}, {ErrorCode::Deferred, "deferred"})

struct Error {
    ErrorCode code = ErrorCode::Internal;
    Subsystem subsystem = Subsystem::Domain;
    std::string userMessage;       // plain language, concise
    std::string technicalDetail;   // for logs and --verbose
    bool retryable = false;
    std::string remediation;       // what the user can do, may be empty
};

inline Error makeError(ErrorCode code, Subsystem subsystem, std::string userMessage, std::string technicalDetail = {},
                       bool retryable = false, std::string remediation = {}) {
    return Error{code, subsystem, std::move(userMessage), std::move(technicalDetail), retryable, std::move(remediation)};
}

inline void to_json(nlohmann::json& j, const Error& e) {
    j = nlohmann::json{{"code", e.code},
                       {"subsystem", e.subsystem},
                       {"message", e.userMessage},
                       {"detail", e.technicalDetail},
                       {"retryable", e.retryable},
                       {"remediation", e.remediation}};
}

template <class T>
class [[nodiscard]] Result {
public:
    Result(T value) : v_(std::move(value)) {}      // NOLINT: implicit by design
    Result(Error error) : v_(std::move(error)) {}  // NOLINT: implicit by design

    bool ok() const { return std::holds_alternative<T>(v_); }
    explicit operator bool() const { return ok(); }

    T& value() & { assert(ok()); return std::get<T>(v_); }
    const T& value() const& { assert(ok()); return std::get<T>(v_); }
    T&& value() && { assert(ok()); return std::get<T>(std::move(v_)); }
    const Error& error() const { assert(!ok()); return std::get<Error>(v_); }

    T valueOr(T fallback) const { return ok() ? std::get<T>(v_) : std::move(fallback); }

private:
    std::variant<T, Error> v_;
};

struct Unit {};
using Status = Result<Unit>;
inline Status Ok() { return Unit{}; }

}  // namespace ludoris

// Propagation helpers (MSVC has no statement expressions).
#define LUDORIS_TRY(var, expr)       \
    auto var = (expr);               \
    if (!var) return var.error()
#define LUDORIS_CHECK(expr)                       \
    do {                                          \
        auto ludoris_check_status_ = (expr);      \
        if (!ludoris_check_status_) return ludoris_check_status_.error(); \
    } while (false)
