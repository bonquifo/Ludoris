#pragma once
// GAME_PAGE_PLAN WP5: the measured qualities a setup can be praised for. Each states its numbers and how many
// recordings they come from, needs enough recorded time, and is withheld while a related finding keeps recurring.
#include "game_analysis.h"

namespace ludoris::analysis::game {

struct Strengths {
    std::vector<Item> items;
    std::string note;                  // why none are named; empty when some could be
};

// `recordings` are those of one setup; `numbers` and `rules` were computed from the same ones.
Strengths strengthsOf(const std::vector<const RecordingFacts*>& recordings, const Numbers& numbers, const std::vector<RuleRow>& rules,
                      const GameRulesConfig& config);

}  // namespace ludoris::analysis::game
