#pragma once
// Thresholds of the game analysis across recordings (GAME_PAGE_PLAN WP5). A change to any of them bumps the version,
// so an answer is never mistaken for one made by other rules.
#include <cstdint>

namespace ludoris::analysis::game {

inline constexpr const char* kGameRulesVersion = "game/1.0.0";

struct GameRulesConfig {
    double minRecordingSeconds = 120.0;      // shorter recordings are listed as left out
    int recurringMinRecordings = 2;          // triggered in at least this many ...
    double recurringShare = 0.5;             // ... and at least this share of the recordings or of the time
    int strengthMinRecordings = 2;           // a strength needs this many recordings ...
    double strengthMinSeconds = 1800.0;      // ... or this much recorded time
    double longRecordingSeconds = 1800.0;    // "over long play"
    double evenPacingShare = 0.75;           // 1 % low at least this share of the average
    double rareStutterPer10Minutes = 1.0;    // fewer stutters than this
    double shownShare = 0.98;                // frames shown, of the frames drawn
    double busiestThreadCores = 0.70;        // busiest thread below this share of a core (95th percentile)
    double gameLogicalShare = 0.5;           // and the game keeping fewer than this share of the logical processors busy
    double vramPeakShare = 0.80;             // most video memory used, of the card's total
    double ramAvailableShare = 0.20;         // least memory still free, of the installed memory
};

}  // namespace ludoris::analysis::game
