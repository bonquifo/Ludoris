#pragma once
// "Watch for game launches". Only while the player has it on: every two seconds the running programs are compared with
// the games in the library, and a game that started is recorded through the same capture as a manual one. Unless the
// player turned that off, a full-screen program that is not in the library is offered to them; it is added only if they
// say so. Nothing is drawn over the game and no window is opened.
#include "app_controller.h"
#include "application/game_watch.h"
#include "application/open_programs.h"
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

    // The program the player is being asked about, if any.
    const std::optional<application::OpenProgram>& offer() const { return offer_; }
    // Adds it to the library; watching then records it, now if it is still running and otherwise when it next starts.
    void acceptOffer();
    void refuseOffer();   // not a game: never asked about again

signals:
    void offerChanged();
    void offerNotice();                                  // time to draw the player's attention to the offer
    void offerAnswered(const QString& message);          // what came of accepting it
    void libraryChanged();

private:
    void look();
    void lookForNewGame();
    void setOffer(std::optional<application::OpenProgram> offer);
    void record(const application::RunningGame& game);
    void arm(const application::RunningGame& game);

    AppController& controller_;
    CaptureController& capture_;
    application::GameWatch watch_;
    application::NewGameFinder finder_;
    std::optional<application::OpenProgram> offer_;
    bool reminded_ = false;    // the player was told again after leaving the offered program
    QTimer timer_;
    QString problem_;
    bool preparing_ = false;   // a game is being added or inspected before it is recorded
    bool arming_ = false;      // the capture being armed was started here
};

}  // namespace ludoris::desktop
