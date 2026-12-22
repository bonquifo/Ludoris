#pragma once
#include "../domain/result.h"

namespace ludoris::cli {

// Documented, stable process exit codes.
enum ExitCode : int {
    kExitOk = 0,
    kExitInternal = 1,
    kExitValidation = 2,    // usage or validation error
    kExitUnavailable = 3,   // capability, permission or prerequisite unavailable
    kExitIo = 4,            // I/O or collection error
    kExitCanceled = 5,
};

inline int exitCodeFor(ErrorCode code) {
    switch (code) {
        case ErrorCode::InvalidArgument:
        case ErrorCode::ValidationFailed:
        case ErrorCode::NotFound:
        case ErrorCode::AlreadyExists:
        case ErrorCode::ParseError:
        case ErrorCode::UnsupportedFormat:
        case ErrorCode::LimitExceeded:
        case ErrorCode::Ambiguous:
        case ErrorCode::BuildChanged:
        case ErrorCode::PathUnsafe:
        case ErrorCode::InvalidState:
        case ErrorCode::Overflow:
            return kExitValidation;
        case ErrorCode::Unsupported:
        case ErrorCode::Denied:
        case ErrorCode::Unavailable:
        case ErrorCode::StoreBusy:
        case ErrorCode::RightsDenied:
        case ErrorCode::SessionConflict:
        case ErrorCode::Deferred:
        case ErrorCode::SchemaNewerThanApp:
            return kExitUnavailable;
        case ErrorCode::IoError:
        case ErrorCode::DiskFull:
        case ErrorCode::ProviderFailure:
        case ErrorCode::SchemaMismatch:
        case ErrorCode::Timeout:
        case ErrorCode::IntegrityError:
        case ErrorCode::MigrationFailed:
            return kExitIo;
        case ErrorCode::Canceled:
            return kExitCanceled;
        case ErrorCode::Internal:
            return kExitInternal;
    }
    return kExitInternal;
}

}  // namespace ludoris::cli
