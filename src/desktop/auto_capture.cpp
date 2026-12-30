#include "auto_capture.h"

#include "capture/desktop_windows.h"
#include "capture/process_watcher.h"
#include "application/game_identity.h"
#include "application/protection_policy.h"
#include "inspection/inspection_service.h"
#include "platform/text.h"

#include <algorithm>

namespace ludoris::desktop {

AutoCapture::AutoCapture(AppController& controller, CaptureController& capture, QObject* parent)
    : QObject(parent), controller_(controller), capture_(capture), watch_(capture::makeSystemProcessApi()),
      finder_(capture::makeSystemDesktopWindows(), capture::makeSystemProcessApi(), application::systemProgramFilter()) {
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
    else {
        timer_.stop();
        setOffer(std::nullopt);
    }
}

void AutoCapture::look() {
    if (preparing_ || capture_.active()) return;
    const auto games = application::watchedGames(controller_.store());
    if (!games) return;   // asked again in two seconds
    if (const auto game = watch_.scan(games.value())) record(*game);
    else lookForNewGame();
}

void AutoCapture::lookForNewGame() {
    if (!controller_.flag("background.offer_new_games")) return setOffer(std::nullopt);
    const auto library = application::libraryPrograms(controller_.store());
    if (!library) return;
    if (offer_) {
        const auto& paths = library.value().paths;
        if (std::find(paths.begin(), paths.end(), offer_->program) != paths.end()) {
            setOffer(std::nullopt);   // added by hand meanwhile
        } else if (!reminded_ && !finder_.inFront(offer_->pid)) {
            // Windows may have held the first notice back while the screen was full; this one is seen.
            reminded_ = true;
            emit offerNotice();
        }
    }
    if (auto found = finder_.scan(library.value(), application::ignoredPrograms(controller_.store()))) {
        setOffer(std::move(found));
        emit offerNotice();
    }
}

void AutoCapture::setOffer(std::optional<application::OpenProgram> offer) {
    if (!offer && !offer_) return;
    offer_ = std::move(offer);
    reminded_ = false;
    emit offerChanged();
}

void AutoCapture::acceptOffer() {
    if (!offer_ || preparing_) return;
    const std::filesystem::path program = offer_->program;
    const QString name = QString::fromStdWString(program.stem().wstring());
    setOffer(std::nullopt);
    preparing_ = true;
    AppController* c = &controller_;
    controller_.run(
        [c, program] { return application::addProgram(c->store(), program); },
        [this, name](Result<application::AddedProgram> added) {
            preparing_ = false;
            if (!added) {
                emit offerAnswered(tr("%1 could not be added: %2").arg(name, QString::fromStdString(added.error().userMessage)));
                return;
            }
            emit libraryChanged();
            emit offerAnswered(added.value().warning.empty()
                                   ? tr("%1 is in your library. Ludoris records it while it runs and each time it starts.").arg(name)
                                   : tr("%1 was added, but its files could not be inspected: %2")
                                         .arg(name, QString::fromStdString(added.value().warning)));
        });
}

void AutoCapture::refuseOffer() {
    if (!offer_) return;
    const auto saved = application::ignoreProgram(controller_.store(), offer_->program);
    setOffer(std::nullopt);
    if (!saved) emit offerAnswered(QString::fromStdString(saved.error().userMessage));
}

void AutoCapture::record(const application::RunningGame& game) {
    if (!game.updated && !application::inspectionOutdated(controller_.store(), game.id)) {
        arm(game);
        return;
    }
    // The program was replaced by an update, or checked for anti-cheat with an older list. It is inspected again, so the recording is tied to the build that runs.
    preparing_ = true;
    AppController* c = &controller_;
    controller_.run(
        [c, id = game.id] {
            inspection::InspectionService inspector(c->store());
            const auto result = inspector.inspect(id, {});
            (void)application::identifyProfile(c->store(), id, application::systemIdentitySources());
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
