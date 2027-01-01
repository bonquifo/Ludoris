#pragma once
// GAME_SUMMARY_PLAN: the standard summary of a game from the recordings of one setup. Pure: the same input gives the
// same words. Thresholds are starting values in SummaryConfig.
#include "game_analysis.h"

#include <vector>

namespace ludoris::analysis::game {

inline constexpr const char* kSummaryConfigVersion = "summary_config/1.0";

struct SummaryConfig {
    double labelMostly = 0.60;        // share of play for "mostly" and "frame-capped"
    double labelOther = 0.20;         // the other part must stay under this; each part this much makes it "mixed"
    double capSeenShare = 0.20;       // stretches capped, for a cap measured from the frames
    double goalReached = 0.95;        // a stretch holds the goal at this share of it
    double goalMet = 0.90;            // share of play that must hold it
    double goalReachable = 0.20;      // below this, the cap is above what the PC does
    double bottleneckShare = 0.20;    // of the stretches below the goal
    // Steadiness (milliseconds and shares).
    double smoothSpreadMs = 4.0, roughSpreadMs = 12.0;
    double smoothLowShare = 0.60, roughLowShare = 0.50;
    double smoothHitches = 60.0, roughHitches = 300.0;    // an hour
    // Weak links.
    double vramFull = 0.90, ramLow = 0.10, heatShare = 0.05;
    double efficiencyLow = 0.85;
    double findingShare = 0.05;       // of play, to be listed
};

GameSummary summarise(const std::vector<const RecordingFacts*>& recordings, const Numbers& numbers, const std::vector<RuleRow>& rules,
                      const SummaryConfig& config = {});

// "one a minute", "one every 20 seconds".
std::string hitchRate(double perHour);

}  // namespace ludoris::analysis::game
