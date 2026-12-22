#pragma once
// Bounded, rotating local diagnostics log. Never uploaded. Callers must not log paths, user names or binary contents.
#include "../domain/result.h"

#include <filesystem>
#include <string_view>

namespace ludoris {

enum class LogLevel { Debug, Info, Warn, Error };

class Logger {
public:
    static Logger& instance();

    // Opens <dir>\ludoris.log (append). Rotates to .1 .. .keep when the file exceeds maxBytes. Safe to call again
    // with another directory (the previous file is closed).
    Status open(const std::filesystem::path& dir, std::int64_t maxBytes = 2 * 1024 * 1024, int keep = 3);
    void close();
    void log(LogLevel level, std::string_view subsystem, std::string_view message);

private:
    Logger() = default;
    struct Impl;
    Impl* impl();
};

inline void logInfo(std::string_view subsystem, std::string_view message) { Logger::instance().log(LogLevel::Info, subsystem, message); }
inline void logWarn(std::string_view subsystem, std::string_view message) { Logger::instance().log(LogLevel::Warn, subsystem, message); }
inline void logError(std::string_view subsystem, std::string_view message) { Logger::instance().log(LogLevel::Error, subsystem, message); }

}  // namespace ludoris
