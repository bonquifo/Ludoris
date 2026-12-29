#pragma once
// "How this game works" (GAME_INSIGHT_PLAN WP6): gathers what inspection, settings and recordings hold about one game,
// asks analysis/traits for the estimates, and says them in fixed plain words. "Shows" is for direct facts, "seems to"
// for estimates; nothing here says what makes a game run well or badly, and it gives no advice.
#include "../analysis/traits/traits.h"
#include "../storage/store.h"

#include <optional>
#include <string>
#include <vector>

namespace ludoris::application {

struct TraitItem {
    std::string id;
    analysis::traits::Group group = analysis::traits::Group::Graphics;
    std::string title;
    analysis::traits::Level level = analysis::traits::Level::Unknown;
    std::string confidence;             // "Observed", "Likely", "Possible", "Unknown"
    std::string text;                   // one or two sentences
    std::vector<std::string> evidence;  // "Why?": one line for each source
    std::vector<std::string> against;
    std::string experiment;             // the guided experiment that would settle it; empty when none
    std::string experimentLabel;
};

struct HowItWorksView {
    std::string gameName;
    int recordings = 0;
    int otherBuildRecordings = 0;       // left out because they are of another version of the program
    std::vector<TraitItem> items;       // catalogue order, grouped
};

std::string groupTitle(analysis::traits::Group group);

// The inputs of the estimators for one game; `build` empty means the newest build. Recordings are analysed first when the
// store can be written.
Result<analysis::traits::Inputs> traitInputs(storage::Store& store, const GameId& game, const std::optional<BuildId>& build,
                                             int* otherBuilds = nullptr);

TraitItem explainTrait(const analysis::traits::Trait& trait);

Result<HowItWorksView> howItWorks(storage::Store& store, const GameId& game, const std::optional<BuildId>& build = {});

// The items one recording alone showed about the game, for its report.
Result<std::vector<TraitItem>> sessionTraits(storage::Store& store, const SessionId& session);

nlohmann::json traitsJson(const std::vector<analysis::traits::Trait>& traits);
nlohmann::json howItWorksJson(const HowItWorksView& view);
nlohmann::json traitItemsJson(const std::vector<TraitItem>& items);

}  // namespace ludoris::application
