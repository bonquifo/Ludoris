#pragma once
// The one call a recording or the profile page makes: game settings, Windows settings and the NVIDIA profile together.
#include "game_settings.h"
#include "nvidia_profile.h"
#include "windows_settings.h"

#include <cstdint>

namespace ludoris::inspection::settings {

// `nvidia` null: the driver profile is not asked (nvidia stays absent). `nowUtcMicros` is recorded as the time taken.
SettingsSnapshot takeSettingsSnapshot(const GameSettingsRequest& request, const SettingsRoots& roots, NvidiaDrs* nvidia,
                                      std::int64_t nowUtcMicros);

}  // namespace ludoris::inspection::settings
