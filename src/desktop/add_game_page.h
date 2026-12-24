#pragma once
// "Add a game" (screen 03): one explicit file or folder, consent to remember it, read-only inspection, cancel.
#include "app_controller.h"
#include "domain/dto/game.h"

#include <QWidget>

#include <stop_token>

class QButtonGroup;
class QFrame;
class QLabel;
class QProgressBar;
class QPushButton;
class QVBoxLayout;

namespace ludoris::desktop {

class ToggleSwitch;

class AddGamePage : public QWidget {
    Q_OBJECT
public:
    AddGamePage(AppController& controller, QWidget* parent = nullptr);
    ~AddGamePage() override;

    void reset();
    void selectPath(const QString& path);

signals:
    void finished(const ludoris::GameId& game);   // added (and inspected unless the player canceled)
    void canceled();

protected:
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dropEvent(QDropEvent* event) override;

private:
    struct Outcome;
    void chooseRunning();
    void start();
    void cancel();
    void apply(const Outcome& outcome);
    void setBusy(bool busy);
    void showError(const QString& message);

    AppController& controller_;
    QString path_;
    bool busy_ = false;
    std::stop_source operation_;

    QWidget* selection_ = nullptr;
    QLabel* selectedName_ = nullptr;
    QLabel* selectedFolder_ = nullptr;
    QWidget* candidates_ = nullptr;
    QVBoxLayout* candidateList_ = nullptr;
    QButtonGroup* choice_ = nullptr;
    ToggleSwitch* remember_ = nullptr;
    QProgressBar* progress_ = nullptr;
    QLabel* status_ = nullptr;
    QLabel* error_ = nullptr;
    QPushButton* file_ = nullptr;
    QPushButton* folder_ = nullptr;
    QPushButton* running_ = nullptr;
    QPushButton* cancel_ = nullptr;
    QPushButton* inspect_ = nullptr;
};

}  // namespace ludoris::desktop
