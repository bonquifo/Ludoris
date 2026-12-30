#pragma once
// GAME_PAGE_PLAN WP6 B: patterns in when stutters happen, inside a recording and across recordings. No thread names are
// needed, so they work in careful mode too. Every sentence says how sure it is.
#include "game_analysis.h"

#include <string>
#include <vector>

namespace ludoris::analysis::game {

// The spacing of stutters when most of them are evenly spaced (at least five, apart by 10 seconds or more).
struct Spacing {
    double periodSeconds = 0;
    double share = 0;                     // of the gaps within a tenth of the period
};
std::optional<Spacing> regularSpacing(const std::vector<double>& stutterSeconds);

// Share of stutters within two seconds of the game's private memory dropping by a twentieth or more.
std::optional<double> stuttersAtMemoryDrops(const std::vector<double>& stutterSeconds,
                                            const std::vector<std::pair<double, double>>& privateBytes);

// Sentences about the recordings of one setup, and about shader warm-up across all of them (`all`, newest first).
std::vector<std::string> stutterPatterns(const std::vector<const RecordingFacts*>& setup, const std::vector<const RecordingFacts*>& all,
                                         const GameContext& context);

}  // namespace ludoris::analysis::game
