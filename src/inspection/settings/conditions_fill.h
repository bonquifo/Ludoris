#pragma once
// Fills test conditions the player left unknown from a settings snapshot, as Detected, and lists where sources disagree.
// Values the player entered are never changed.
#include "settings_snapshot.h"
#include "../../domain/conditions.h"

#include <string>
#include <vector>

namespace ludoris::inspection::settings {

// Provenance written to Sourced<T>::detail.
inline constexpr const char* kFromGameSettings = "game settings file";
inline constexpr const char* kFromNvidiaProfile = "NVIDIA profile";

struct SettingsConflict {
    std::string field;          // "frame cap" or "VSync"
    std::string first;          // the game's value
    std::string firstSource;
    std::string second;         // the driver's value
    std::string secondSource;
    bool operator==(const SettingsConflict&) const = default;
};

std::vector<SettingsConflict> fillDetectedConditions(TestConditions& conditions, const SettingsSnapshot& snapshot);

}  // namespace ludoris::inspection::settings
