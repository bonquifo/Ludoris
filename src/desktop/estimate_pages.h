#pragma once
// Before you play (screen 06) and Compare builds (screen 12).
#include "application/estimate.h"
#include "page.h"

#include <QStringList>

namespace ludoris::desktop {

class EstimatePage : public Page {
    Q_OBJECT
public:
    explicit EstimatePage(AppController& controller, QWidget* parent = nullptr);
    // Without stated conditions the newest recording's are used.
    void open(const std::optional<GameId>& game, const std::optional<TestConditions>& conditions = std::nullopt);

private:
    void load();
    void show(const application::EstimateView& view);

    AppController& controller_;
    std::optional<GameId> game_;
    std::optional<TestConditions> conditions_;
};

class ComparePage : public Page {
    Q_OBJECT
public:
    explicit ComparePage(AppController& controller, QWidget* parent = nullptr);
    void open(const std::optional<GameId>& game);

private:
    void load();
    void show(const application::CompareView& view);

    AppController& controller_;
    std::optional<GameId> game_;
    std::vector<std::string> extra_;     // graphics cards the player typed, for this run of the app
};

}  // namespace ludoris::desktop
