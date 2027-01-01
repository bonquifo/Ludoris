#pragma once
// GAME_SUMMARY_PLAN §6: each part against what it can do. A check ends as at full rating, below (X of Y) or could not be
// checked. Below rating is a fact about the machine, not a claim that the game is held back by it. An input that was not
// measured gives no claim, and a check that does not apply to this machine is not listed.
#include "summary_types.h"

#include <optional>
#include <string>
#include <vector>

namespace ludoris::analysis::game {

struct Link {
    int generation = 0;
    int width = 0;
};

// "Gen5 x16" or "PCIe 4.0 x4".
std::optional<Link> parseLink(const std::string& text);

struct ModuleRating {
    std::string locator, bankLocator;
    std::optional<int> configuredMts, ratedMts;
};

struct DriveLink {
    std::string volume;                       // "C:"
    bool holdsGame = false;
    std::optional<Link> negotiated, maximum;
};

struct RatingInputs {
    std::string gpuName;
    std::optional<Link> gpuUnderLoad, gpuMaximum;
    std::optional<double> gpuPowerLimitW, gpuDefaultPowerLimitW;
    std::optional<double> bar1Bytes;
    std::vector<ModuleRating> modules;
    std::optional<int> cpuMemoryMts, cpuPcieLanes, cpuMemoryChannels;
    std::vector<DriveLink> drives;
    std::optional<double> refreshHz, maxRefreshHz;
    std::optional<double> cpuClockMaxMhz, cpuBoostMhz;
    std::string noProcessorFigures;           // why there are none; empty when the processor is in the table
};

std::vector<HardwareCheck> checkRatings(const RatingInputs& in);

// The channel a module sits in, from names like "P0 CHANNEL B" or "DIMM_A2"; empty when neither says.
std::string memoryChannelOf(const std::string& locator, const std::string& bankLocator);

}  // namespace ludoris::analysis::game
