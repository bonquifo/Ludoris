#pragma once
// "How this game works" (GAME_INSIGHT_PLAN WP6 and WP7): what the files, settings and recordings show, with how sure each
// item is and why, and the guided experiments that answer what they leave open.
#include "app_controller.h"
#include "application/engine_section.h"
#include "application/experiments.h"
#include "application/traits_explain.h"

#include <QWidget>

#include <optional>
#include <vector>

class QComboBox;
class QLabel;
class QPushButton;
class QVBoxLayout;

namespace ludoris::desktop {

// A dialog with the items one recording showed.
void showTraits(QWidget* parent, const std::vector<application::TraitItem>& items);

class HowItWorksPage : public QWidget {
    Q_OBJECT
public:
    explicit HowItWorksPage(AppController& controller, QWidget* parent = nullptr);

    void setGame(const std::optional<GameId>& game);
    void reload();
    // Inside the game page: no title, way back or outer margins of its own.
    void setEmbedded(bool embedded);

signals:
    void backRequested();
    void captureRequested();

private:
    struct Loaded {
        Result<application::HowItWorksView> view;
        Result<std::vector<application::ExperimentView>> experiments;
        Result<std::vector<application::SessionChoice>> sessions;
        Result<application::EngineSection> engine;
        std::string stamp;   // what this was made from
    };
    void show(const Loaded& loaded);
    void showExperiments(const Loaded& loaded);
    void start();
    void finish(const std::string& experiment, const std::optional<SessionId>& second);
    void remove(const std::string& experiment);

    AppController& controller_;
    std::optional<GameId> game_;
    std::vector<application::SessionChoice> sessions_;
    quint64 generation_ = 0;
    std::string stamp_;        // of what is shown; empty when nothing is
    bool loading_ = false;

    QVBoxLayout* page_ = nullptr;
    QLabel* title_ = nullptr;
    QPushButton* back_ = nullptr;
    QLabel* subtitle_ = nullptr;
    QLabel* status_ = nullptr;
    QVBoxLayout* items_ = nullptr;
    QVBoxLayout* experiments_ = nullptr;
    QComboBox* question_ = nullptr;
    QComboBox* first_ = nullptr;
    QLabel* instructions_ = nullptr;
    QPushButton* start_ = nullptr;
};

}  // namespace ludoris::desktop
