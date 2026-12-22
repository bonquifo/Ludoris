#pragma once
// Shared by CLI commands that need the local data store.
#include "../platform/text.h"
#include "../storage/store.h"
#include "output.h"

namespace ludoris::cli {

inline Result<std::unique_ptr<storage::Store>> openStore(const CliContext& ctx,
                                                         storage::OpenMode mode = storage::OpenMode::ReadWrite) {
    return storage::Store::open(std::filesystem::path(fromUtf8(ctx.dataDir)), mode);
}

// Emits an error envelope and records the exit code.
inline void fail(CliContext& ctx, const std::string& command, const Error& e) {
    ctx.exitCode = emitError(command, e, ctx.verbose);
}

}  // namespace ludoris::cli
