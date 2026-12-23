#pragma once
// The one capture the app can run. Arming happens on the worker thread; a second thread waits for the outcome, and
// everything reaches the UI as signals. Ludoris only ever waits for the game the player starts.
#include "app_controller.h"
#include "application/capture_setup.h"
#include "capture/capture_service.h"

#include <QObject>
#include <QString>

#include <memory>
#include <thread>

namespace ludoris::desktop {

class CaptureController : public QObject {
    Q_OBJECT
public:
    enum class Phase { Idle, Starting, Armed, Recording, Finishing };

    explicit CaptureController(AppController& controller);
    ~CaptureController() override;   // a running capture is stopped and saved first

    Phase phase() const { return phase_; }
    bool active() const { return phase_ != Phase::Idle; }
    const CaptureStatus& status() const { return status_; }
    const GameId& game() const { return game_; }
    const QString& gameName() const { return gameName_; }
    int recordLimitSeconds() const { return recordLimit_; }
    bool stopsOnExit() const { return stopsOnExit_; }
    // Whether the capture now running was armed with the in-game readout.
    bool showsOverlay() const { return overlay_; }

    void arm(const application::CaptureChoices& choices, const QString& gameName);
    void stop();       // while waiting this calls the capture off; while recording it saves it
    void discard();
    // Ludoris is being closed from outside: stops and saves, and returns once that is done.
    void shutdown();
    void attach(std::uint32_t pid);
    std::vector<ProcessIdentity> candidates() const;

signals:
    void changed();                                   // phase or status
    void failed(const QString& message);              // could not arm, or the recording failed
    void saved(const ludoris::SessionId& session, const ludoris::GameId& game);
    void ended(const QString& message);               // called off or discarded

private:
    void setPhase(Phase phase);
    void onStatus(const CaptureStatus& status);
    void onOutcome(Result<capture::CaptureOutcome> outcome);
    void join();

    AppController& controller_;
    std::shared_ptr<capture::CaptureService> service_;
    std::thread waiter_;
    Phase phase_ = Phase::Idle;
    CaptureStatus status_;
    GameId game_;
    QString gameName_;
    int recordLimit_ = 1800;
    bool stopsOnExit_ = true;
    bool overlay_ = false;
    bool stopRequested_ = false;
};

}  // namespace ludoris::desktop
