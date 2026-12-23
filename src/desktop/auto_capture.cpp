#include "auto_capture.h"

#include "capture/process_watcher.h"
#include "inspection/inspection_service.h"

namespace ludoris::desktop {

AutoCapture::AutoCapture(AppController& controller, CaptureController& capture, QObject* parent)
    : QObject(parent), controller_(controller), capture_(capture), watch_(capture::makeSystemProcessApi()) {
    timer_.setInterval(2000);
    connect(&timer_, &QTimer::timeout, this, &AutoCapture::look);
    // Whatever is being recorded, by hand or from here, is not recorded a second time when it is stopped early.
    connect(&capture_, &CaptureController::changed, this, [this] {
        if (const auto& process = capture_.status().process) watch_.markHandled(process->pid, process->creationFiletime);
        if (capture_.phase() == CaptureController::Phase::Recording) arming_ = false;
    });
    connect(&capture_, &CaptureController::failed, this, [this](const QString& message) {
        if (arming_) problem_ = message;
        arming_ = false;
    });
}

void AutoCapture::setEnabled(bool on) {
    if (on == timer_.isActive()) return;
    problem_.clear();
    if (on) timer_.start();
    else timer_.stop();
}

void AutoCapture::look() {
    if (preparing_ || capture_.active()) return;
    const auto games = application::watchedGames(controller_.store());
    if (!games) return;   // asked again in two seconds
    if (const auto game = watch_.scan(games.value())) record(*game);
}

void AutoCapture::record(const application::RunningGame& game) {
    if (!game.updated) {
        arm(game);
        return;
    }
    // The program was replaced by an update. It is inspected again, so the recording is tied to the build that runs.
    preparing_ = true;
    AppController* c = &controller_;
    controller_.run(
        [c, id = game.id] {
            inspection::InspectionService inspector(c->store());
            const auto result = inspector.inspect(id, {});
            return result ? std::string() : result.error().userMessage;
        },
        [this, game](std::string error) {
            preparing_ = false;
            if (!timer_.isActive()) return;   // switched off meanwhile
            if (error.empty()) arm(game);
            else problem_ = QString::fromStdString(error);
        });
}

void AutoCapture::arm(const application::RunningGame& game) {
    if (capture_.active()) return;
    application::CaptureChoices choices;
    choices.game = game.id;
    choices.armTimeoutSeconds = 60;   // the game is running already; if it has gone, stop waiting soon
    problem_.clear();
    arming_ = true;
    capture_.arm(choices, QString::fromStdString(game.name));
}

}  // namespace ludoris::desktop
