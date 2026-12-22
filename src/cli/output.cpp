#include "output.h"

#include "exit_codes.h"

#include <cstdio>
#include <iostream>

namespace ludoris::cli {

namespace {
void writeStdout(const nlohmann::json& doc) {
    // dump() produces UTF-8; write bytes directly so the console code page cannot corrupt them.
    const std::string text = doc.dump(2) + "\n";
    std::fwrite(text.data(), 1, text.size(), stdout);
    std::fflush(stdout);
}
}  // namespace

int emitSuccess(const std::string& command, const nlohmann::json& data) {
    writeStdout(nlohmann::json{{"schema", kCliSchema}, {"command", command}, {"ok", true}, {"data", data}});
    return kExitOk;
}

int emitError(const std::string& command, const Error& error, bool verbose) {
    nlohmann::json err = error;
    if (!verbose) err.erase("detail");
    writeStdout(nlohmann::json{{"schema", kCliSchema}, {"command", command}, {"ok", false}, {"error", err}});
    std::cerr << "error: " << error.userMessage << "\n";
    if (!error.remediation.empty()) std::cerr << "hint: " << error.remediation << "\n";
    if (verbose && !error.technicalDetail.empty()) std::cerr << "detail: " << error.technicalDetail << "\n";
    return exitCodeFor(error.code);
}

void hint(const std::string& message) { std::cerr << message << "\n"; }

}  // namespace ludoris::cli
