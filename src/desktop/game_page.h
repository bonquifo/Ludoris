#pragma once
// One game: its cover, launcher, status and anti-cheat chip, and the tabs Overview, Sessions, Estimates, How it works,
// Files and code, and Settings (GAME_PAGE_PLAN WP7). Every screen about a game is shown inside it.
#include "app_controller.h"
#include "application/game_page.h"
#include "page.h"

#include <QWidget>

#include <optional>

class QButtonGroup;
class QHBoxLayout;
class QLabel;
class QPushButton;
class QStackedWidget;

namespace ludoris::desktop {

class ComparePage;
class EstimatePage;
class FindingsPage;
class HistoryPage;
class HowItWorksPage;
class OverviewPage;
class ProfilePage;
class ReportPage;
class RetestPage;
class SettingsTabPage;
class StructurePage;
class TracePage;

class GamePage : public QWidget {
    Q_OBJECT
public:
    explicit GamePage(AppController& controller, QWidget* parent = nullptr);

    // The tab `tab` of `game`; Sessions shows the history.
    void open(const GameId& game, GameTab tab);
    void showEstimate(const GameId& game, const std::optional<TestConditions>& conditions);
    void showCompare(const GameId& game);
    void showReport(const GameId& game, const SessionId& session, const std::optional<std::string>& rule = {});
    void showTrace(const GameId& game, const SessionId& session, std::optional<double> seconds);
    void showFindings(const GameId& game, const SessionId& session);
    void showRetest(const GameId& game, const std::optional<SessionId>& baseline, const std::optional<SessionId>& candidate);
    void showFiles();        // the file inspection
    void showStructure();
    void showHowItWorks();

    const std::optional<GameId>& game() const { return game_; }
    GameTab tab() const;
    // What the breadcrumb shows after "My games".
    QString crumb() const;

    ProfilePage& profile() { return *profile_; }
    StructurePage& structure() { return *structure_; }
    HowItWorksPage& howItWorks() { return *howItWorks_; }
    HistoryPage& history() { return *history_; }
    ReportPage& report() { return *report_; }
    OverviewPage& overview() { return *overview_; }
    SettingsTabPage& settingsTab() { return *settings_; }

signals:
    void navigate(const ludoris::desktop::Destination& destination);
    void libraryRequested();   // back to My games
    void libraryChanged();
    void crumbChanged();

private:
    void setGame(const GameId& game);
    void reloadHeader();
    void selectTab(GameTab tab);
    void refreshTab();
    void showSessionView(QWidget* view, const QString& name, const std::optional<SessionId>& session);
    void showMenu();
    void checkProgramFile();
    void locateProgram();
    void chooseArtwork();
    void removeArtwork();
    void rename();
    void removeGame();
    void fail(const QString& message);

    AppController& controller_;
    std::optional<GameId> game_;
    std::optional<application::GameHeader> header_;
    std::optional<SessionId> shownSession_;
    QString sessionView_;       // "" for the history, else "Report", "Trace", ...

    QWidget* cover_ = nullptr;
    QLabel* title_ = nullptr;
    QLabel* launcher_ = nullptr;
    QLabel* status_ = nullptr;
    QLabel* protection_ = nullptr;
    QLabel* notice_ = nullptr;
    QPushButton* more_ = nullptr;
    QList<QPushButton*> gameActions_;   // hidden for a removed game, whose reports are still opened here
    QButtonGroup* tabs_ = nullptr;
    QStackedWidget* stack_ = nullptr;

    OverviewPage* overview_ = nullptr;
    QWidget* sessionsTab_ = nullptr;
    QWidget* trail_ = nullptr;
    QHBoxLayout* trailRow_ = nullptr;
    QStackedWidget* sessions_ = nullptr;
    HistoryPage* history_ = nullptr;
    ReportPage* report_ = nullptr;
    TracePage* trace_ = nullptr;
    FindingsPage* findings_ = nullptr;
    RetestPage* retest_ = nullptr;
    QStackedWidget* estimates_ = nullptr;
    QPushButton* beforeButton_ = nullptr;
    QPushButton* compareButton_ = nullptr;
    EstimatePage* estimate_ = nullptr;
    ComparePage* compare_ = nullptr;
    HowItWorksPage* howItWorks_ = nullptr;
    QStackedWidget* files_ = nullptr;
    ProfilePage* profile_ = nullptr;
    StructurePage* structure_ = nullptr;
    SettingsTabPage* settings_ = nullptr;
};

}  // namespace ludoris::desktop
