#pragma once
// The game page's Settings tab: the profile, what the game's settings say now, and what Ludoris does with this game
// (anti-cheat and careful mode, and the in-game readout choice).
#include "application/game_page.h"
#include "page.h"

#include <optional>

namespace ludoris::desktop {

class SettingsNowPanel;

class SettingsTabPage : public Page {
    Q_OBJECT
public:
    explicit SettingsTabPage(AppController& controller, QWidget* parent = nullptr);
    void open(const GameId& game);

signals:
    void changed();
    void locateRequested();
    void artworkRequested();
    void artworkRemovalRequested();
    void renameRequested();

private:
    void show(const application::GameSettingsTab& tab);

    AppController& controller_;
    std::optional<GameId> game_;
};

}  // namespace ludoris::desktop
