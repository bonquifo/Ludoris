#pragma once
// Windows settings that affect games, read-only: GPU scheduling, Game Mode, the graphics preference and windowed
// optimizations for this program, and the power plan.
#include "game_settings.h"

namespace ludoris::inspection::settings {

WindowsSettings readWindowsSettings(const std::filesystem::path& executable, const SettingsRoots& roots);

}  // namespace ludoris::inspection::settings
