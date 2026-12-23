#pragma once
// The application window: its own title bar (top bar with window buttons), the left navigation and the pages.
#include "app_controller.h"

#include <QWidget>

#include <optional>

class QButtonGroup;
class QLabel;
class QPushButton;
class QStackedWidget;
class QVBoxLayout;

namespace ludoris::desktop {

class AddGamePage;
class Drawer;
class HardwarePage;
class LibraryPage;
class ProfilePage;
class StructurePage;

class MainWindow : public QWidget {
    Q_OBJECT
public:
    explicit MainWindow(AppController& controller);

    void showLibrary();
    void showAddGame();
    void showProfile();
    void showStructure();
    void showHardware();
    // The game the profile pages describe: the one last opened.
    void chooseGame(const ludoris::GameId& game);

    LibraryPage& library() { return *library_; }
    AddGamePage& addGame() { return *addGame_; }
    Drawer& drawer() { return *drawer_; }
    ProfilePage& profile() { return *profile_; }
    StructurePage& structure() { return *structure_; }
    HardwarePage& hardware() { return *hardware_; }
    storage::Store* libraryStore() { return &controller_.store(); }

protected:
    bool nativeEvent(const QByteArray& type, void* message, qintptr* result) override;

private:
    QWidget* makeTopBar();
    QWidget* makeSideNav();
    void showPage(QWidget* page, const QString& crumb, QPushButton* nav);
    void loadGraphicsName();

    AppController& controller_;
    QLabel* crumb_ = nullptr;
    QLabel* gpu_ = nullptr;
    QPushButton* gamesNav_ = nullptr;
    QPushButton* profileNav_ = nullptr;
    QPushButton* hardwareNav_ = nullptr;
    HardwarePage* hardware_ = nullptr;
    std::optional<GameId> game_;
    ProfilePage* profile_ = nullptr;
    StructurePage* structure_ = nullptr;
    QStackedWidget* pages_ = nullptr;
    LibraryPage* library_ = nullptr;
    AddGamePage* addGame_ = nullptr;
    Drawer* drawer_ = nullptr;
};

}  // namespace ludoris::desktop
