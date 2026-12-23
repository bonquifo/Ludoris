#pragma once
// "Watch for game launches". Only while the player has it on: every two seconds the running programs are compared with
// the games in the library, and a game that started is recorded through the same capture as a manual one. Nothing is
// drawn over the game and no window is opened.
#include "app_controller.h"
#include "application/game_watch.h"
#include "capture_controller.h"

#include <QObject>
#include <QString>
#include <QTimer>

namespace ludoris::desktop {

class AutoCapture : public QObject {
    Q_OBJECT
public:
    AutoCapture(AppController& controller, CaptureController& capture, QObject* parent = nullptr);

    void setEnabled(bool on);
    bool enabled() const { return timer_.isActive(); }
    // Why the last automatic recording did not start; empty when it did.
    const QString& problem() const { return problem_; }

private:
    void look();
    void record(const application::RunningGame& game);
    void arm(const application::RunningGame& game);

    AppController& controller_;
    CaptureController& capture_;
    application::GameWatch watch_;
    QTimer timer_;
    QString problem_;
    bool preparing_ = false;   // an updated game is being inspected before it is recorded
    bool arming_ = false;      // the capture being armed was started here
};

}  // namespace ludoris::desktop
