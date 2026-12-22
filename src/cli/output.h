#pragma once
#include "../domain/result.h"

#include <stop_token>
#include <string>

namespace ludoris::cli {

inline constexpr const char* kCliSchema = "ludoris.cli/1.0";

struct CliContext {
    std::stop_token stop;                 // set by Ctrl+C / Ctrl+Break
    std::string dataDir;                  // empty = default location under %LOCALAPPDATA%\Ludoris
    bool verbose = false;
    int exitCode = 0;                     // set by the command that ran
};

// Machine-readable output goes to stdout only (one JSON document). Hints and progress go to stderr.
int emitSuccess(const std::string& command, const nlohmann::json& data);
int emitError(const std::string& command, const Error& error, bool verbose);
void hint(const std::string& message);

}  // namespace ludoris::cli
