#pragma once
// "Game profile" (file inspection, screen 04) and "Structure and evidence" (screen 16).
#include "app_controller.h"
#include "application/deep_analyzer.h"
#include "application/game_profile.h"
#include "application/settings_capture.h"

#include <QWidget>

#include <optional>
#include <stop_token>

class QButtonGroup;
class QLabel;
class QPlainTextEdit;
class QPushButton;
class QStackedWidget;
class QVBoxLayout;

namespace ludoris::desktop {

// What a game's settings file, Windows and the driver say now, with the file the player may point to.
class SettingsNowPanel : public QWidget {
    Q_OBJECT
public:
    explicit SettingsNowPanel(AppController& controller, QWidget* parent = nullptr);
    void setGame(const std::optional<GameId>& game);

private:
    void reload();
    void show(const Result<application::GameSettingsView>& settings);
    void chooseSettingsFile(bool forget);

    AppController& controller_;
    std::optional<GameId> game_;
    quint64 generation_ = 0;
    QVBoxLayout* settings_ = nullptr;
    QPushButton* forgetFile_ = nullptr;
    QLabel* error_ = nullptr;
};

class ProfilePage : public QWidget {
    Q_OBJECT
public:
    ProfilePage(AppController& controller, QWidget* parent = nullptr);
    ~ProfilePage() override;

    void setGame(const std::optional<GameId>& game);
    void reload();
    // Inside the game page: no title or outer margins of its own.
    void setEmbedded(bool embedded);

signals:
    void loaded(const ludoris::application::GameProfileView& view);
    void structureRequested();
    void howItWorksRequested();
    void estimateRequested();
    void hardwareRequested();
    void captureRequested();
    void libraryRequested();
    void libraryChanged();
    void toolsRequested();   // the Preferences screen, to choose the Ghidra and Java folders

private:
    void show(const application::GameProfileView& view);
    void inspect(bool deep);
    void askDeepAnalysis();
    void updateActions();

    AppController& controller_;
    std::optional<GameId> game_;
    std::optional<application::GameProfileView> view_;
    bool busy_ = false;
    application::DeepReader deepReader_ = application::DeepReader::Unknown;
    std::stop_source operation_;
    quint64 generation_ = 0;

    QStackedWidget* stack_ = nullptr;
    QWidget* noGame_ = nullptr;
    QWidget* content_ = nullptr;
    QLabel* subtitle_ = nullptr;
    QLabel* status_ = nullptr;
    QPushButton* inspect_ = nullptr;
    QPushButton* deep_ = nullptr;
    QLabel* deepReason_ = nullptr;
    QPushButton* tools_ = nullptr;
    QVBoxLayout* rows_ = nullptr;
    QPushButton* structure_ = nullptr;
    QWidget* graphicsCard_ = nullptr;
    QLabel* graphicsTitle_ = nullptr;
    QLabel* graphicsModules_ = nullptr;
    QVBoxLayout* outer_ = nullptr;
    QLabel* title_ = nullptr;
};

class StructurePage : public QWidget {
    Q_OBJECT
public:
    explicit StructurePage(QWidget* parent = nullptr);

    void show(const application::GameProfileView& view);
    void select(int area);
    void setEmbedded(bool embedded);

signals:
    void backRequested();

private:
    void showArea(int index);

    std::optional<application::GameProfileView> view_;
    QVBoxLayout* page_ = nullptr;
    QLabel* title_ = nullptr;
    QLabel* subtitle_ = nullptr;
    QLabel* coverage_ = nullptr;
    QLabel* codeCoverage_ = nullptr;
    QVBoxLayout* list_ = nullptr;
    QButtonGroup* group_ = nullptr;
    QLabel* eyebrow_ = nullptr;
    QLabel* heading_ = nullptr;
    QLabel* explain_ = nullptr;
    QPlainTextEdit* references_ = nullptr;
    QLabel* conclusion_ = nullptr;
};

}  // namespace ludoris::desktop
