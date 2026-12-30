#pragma once
// GAME_PAGE_PLAN WP6, user decision Q5: a Unity or Unreal game's own log, read once after the game has closed. Read-only:
// at most the last 4 MiB, and only the values engine_log_rules.json recognizes are kept. No line of the log, path, user
// name or address is stored.
#include "engine_facts.h"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>

#include <nlohmann/json.hpp>

namespace ludoris::inspection::engine {

struct LogFolders {
    std::filesystem::path localAppData;     // %LOCALAPPDATA%
    std::filesystem::path localAppDataLow;  // %USERPROFILE%\AppData\LocalLow
};
LogFolders userLogFolders();

// Where this game writes its log; nullopt when its files do not say enough to know.
std::optional<std::filesystem::path> engineLogPath(const EngineFacts& facts, const LogFolders& folders);

// {"engine","status",...}: status is ok | not_written | not_this_run | unreadable. With ok, also "values" (engine_version,
// graphics_api, feature_level, shader_model, gpu, vram_mb, job_workers), "memory_setup", "counts" (shader_messages,
// load_errors) and "crash". The log counts as this run's when it was last written between fromUnixMicros and toUnixMicros.
// nullopt when the game is neither Unity nor Unreal, or where it would write is unknown.
std::optional<nlohmann::json> readEngineLog(const EngineFacts& facts, const LogFolders& folders, std::int64_t fromUnixMicros,
                                            std::int64_t toUnixMicros);

// The recognized values of one log's text.
nlohmann::json recognizedLogValues(const std::string& engine, const std::string& text);

}  // namespace ludoris::inspection::engine
