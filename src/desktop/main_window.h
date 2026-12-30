#pragma once
// The application window: its own title bar (top bar with window buttons), the left navigation and the pages.
#include "app_controller.h"
#include "capture_controller.h"
#include "page.h"

#include <QWidget>

#include <memory>
#include <optional>

class QButtonGroup;
class QLabel;
class QPushButton;
class QStackedWidget;
class QVBoxLayout;

namespace ludoris::desktop {

class AddGamePage;
class CapturePage;
class GamePage;
class HistoryPage;
class PreferencesPage;
class RecentPage;
class ReportPage;
class Tray;
class HardwarePage;
class LibraryPage;
class ProfilePage;
class StructurePage;
class HowItWorksPage;

class AutoCapture;
class Overlay;

class MainWindow : public QWidget {
    Q_OBJECT
public:
    MainWindow(AppController& controller, CaptureController& capture);
    ~MainWindow() override;

    // Every screen change goes through here; a missing game or session means the one last looked at.
    void go(const Destination& destination);

    void showLibrary();
    void showAddGame();
    // Brings the window forward on "Add a game" with `path` chosen; the player still starts the inspection.
    void openPath(const QString& path);
    // The game page of the chosen game, on its Overview or a given tab.
    void showGame(GameTab tab = GameTab::Overview);
    void showProfile();
    void showStructure();
    void showHowItWorks();
    void showHardware();
    void showRecent();
    // The game the pages describe: the one last opened.
    void chooseGame(const ludoris::GameId& game);

    LibraryPage& library() { return *library_; }
    AddGamePage& addGame() { return *addGame_; }
    GamePage& gamePage() { return *gamePage_; }
    ProfilePage& profile();
    StructurePage& structure();
    HowItWorksPage& howItWorks();
    HardwarePage& hardware() { return *hardware_; }
    RecentPage& recent() { return *recent_; }
    storage::Store* libraryStore() { return &controller_.store(); }
    HistoryPage& history();
    ReportPage& report();
    Tray& tray() { return *tray_; }
    Overlay& overlay() { return *overlay_; }
    // Puts the window on screen (from the tray). Never called while a recording is running unless the player asked.
    void reveal();

protected:
    bool nativeEvent(const QByteArray& type, void* message, qintptr* result) override;
    void closeEvent(QCloseEvent* event) override;

private:
    QWidget* makeTopBar();
    QWidget* makeSideNav();
    // The strip above the pages that asks about a game found while watching, and says what came of it.
    QWidget* makeOfferBar();
    void showOffer();
    void showOfferResult(const QString& message);
    void showPage(QWidget* page, const QString& crumb, QPushButton* nav);
    void loadGraphicsName();
    void connectPage(Page* page);
    void updateCaptureState();
    void setWatching(bool on);
    // Closing the window keeps Ludoris in the tray (asked for directly, or because it is watching for games).
    bool staysInTray();
    void finishCapture(const SessionId& session, const GameId& game);
    // The game a recording belongs to.
    std::optional<GameId> gameOf(const std::optional<SessionId>& session);
    void showGamePage();
    // Stop & save, discard, keep running or stay: asked before anything would end a capture.
    void confirmEndCapture();
    void quit();

    AppController& controller_;
    CaptureController& capture_;
    std::unique_ptr<Tray> tray_;
    AutoCapture* watch_ = nullptr;
    std::unique_ptr<Overlay> overlay_;   // a window of its own, so it can sit over the game while this one is hidden
    CapturePage* capturePage_ = nullptr;
    GamePage* gamePage_ = nullptr;
    RecentPage* recent_ = nullptr;
    PreferencesPage* preferences_ = nullptr;
    QPushButton* captureNav_ = nullptr;
    QPushButton* sessionsNav_ = nullptr;
    QPushButton* preferencesNav_ = nullptr;
    QLabel* captureDot_ = nullptr;
    QLabel* captureText_ = nullptr;
    std::optional<SessionId> session_;
    std::optional<SessionId> baseline_, candidate_;
    bool reviewRequested_ = false;
    bool quitWhenSaved_ = false;
    QLabel* crumb_ = nullptr;
    QLabel* gpu_ = nullptr;
    QPushButton* gamesNav_ = nullptr;
    QPushButton* hardwareNav_ = nullptr;
    HardwarePage* hardware_ = nullptr;
    std::optional<GameId> game_;
    QStackedWidget* pages_ = nullptr;
    LibraryPage* library_ = nullptr;
    AddGamePage* addGame_ = nullptr;
    QWidget* offerBar_ = nullptr;
    QLabel* offerText_ = nullptr;
    QPushButton* offerAdd_ = nullptr;
    QPushButton* offerRefuse_ = nullptr;
    QPushButton* offerClose_ = nullptr;
};

}  // namespace ludoris::desktop
