#pragma once
// The game page's Overview (GAME_PAGE_PLAN WP7): the game analysis built from all of a game's recordings.
#include "application/engine_section.h"
#include "application/game_analysis.h"
#include "application/game_profile.h"
#include "page.h"

#include <optional>
#include <string>

namespace ludoris::desktop {

class OverviewPage : public Page {
    Q_OBJECT
public:
    explicit OverviewPage(AppController& controller, QWidget* parent = nullptr);
    void open(const GameId& game);

private:
    struct Data {
        Result<application::GameAnalysisView> analysis;
        Result<application::EngineSection> engine;
        std::optional<application::GameProfileView> files;   // read when there is no recording to show
        std::string stamp;                                   // what this was made from
    };
    void load();
    void show(const Data& found);
    void showWithoutRecordings(const Data& found);
    void addRecent(const application::GameAnalysisView& view);

    AppController& controller_;
    std::optional<GameId> game_;
    analysis::game::SetupChoice choice_;
    std::string stamp_;        // of what is shown; empty when nothing is
    bool loading_ = false;
};

}  // namespace ludoris::desktop
