#include "capture_controller.h"

#include "application/settings_capture.h"
#include "capture/session_finalizer.h"

#include <QMetaObject>

namespace ludoris::desktop {

namespace {

struct Armed {
    std::shared_ptr<capture::CaptureService> service;
    std::optional<SessionId> session;
    int recordLimit = 0;
    std::string error;
};

}  // namespace

CaptureController::CaptureController(AppController& controller) : controller_(controller) {}

CaptureController::~CaptureController() { shutdown(); }

void CaptureController::shutdown() {
    if (service_) service_->requestAppExit();
    join();
}

void CaptureController::join() {
    if (waiter_.joinable()) waiter_.join();
}

void CaptureController::setPhase(Phase phase) {
    phase_ = phase;
    emit changed();
}

void CaptureController::arm(const application::CaptureChoices& chosen, const QString& gameName) {
    if (active()) return;
    join();
    application::CaptureChoices choices = chosen;
    choices.overlay = controller_.flag("overlay.enabled");   // fixed for the whole recording, and saved with it
    overlay_ = choices.overlay;
    game_ = choices.game;
    gameName_ = gameName;
    stopsOnExit_ = choices.stopOnExit;
    stopRequested_ = false;
    status_ = {};
    setPhase(Phase::Starting);

    AppController* c = &controller_;
    CaptureController* self = this;
    controller_.run(
        [c, self, choices] {
            Armed out;
            // Leftovers of a capture that was cut off are reconciled before a new one begins.
            (void)capture::reconcileStaging(c->store());
            const auto request = application::captureRequest(c->store(), *c->hardware(), choices);
            if (!request) {
                out.error = request.error().userMessage;
                return out;
            }
            out.recordLimit = request.value().recordLimitSeconds;
            out.service = std::make_shared<capture::CaptureService>(application::captureDeps(c->store(), c->hardware()));
            // The service already limits these to four a second.
            out.service->setStatusListener([self](const CaptureStatus& status) {
                QMetaObject::invokeMethod(self, [self, status] { self->onStatus(status); }, Qt::QueuedConnection);
            });
            const auto session = out.service->arm(request.value());
            if (!session) out.error = session.error().userMessage;
            else out.session = session.value();
            return out;
        },
        [this](Armed armed) {
            if (!armed.session) {
                setPhase(Phase::Idle);
                emit failed(QString::fromStdString(armed.error));
                return;
            }
            service_ = std::move(armed.service);
            recordLimit_ = armed.recordLimit;
            if (phase_ == Phase::Starting) setPhase(Phase::Armed);
            waiter_ = std::thread([this, service = service_] {
                auto outcome = std::make_shared<Result<capture::CaptureOutcome>>(service->wait());
                QMetaObject::invokeMethod(this, [this, outcome] { onOutcome(std::move(*outcome)); }, Qt::QueuedConnection);
            });
            if (stopRequested_) stop();   // asked while still arming
        });
}

void CaptureController::onStatus(const CaptureStatus& status) {
    if (phase_ == Phase::Idle) return;
    status_ = status;
    if (!status.readout) overlay_ = false;   // the launch check turned the in-game readout off
    switch (status.state) {
        case CaptureState::Armed: setPhase(Phase::Armed); break;
        case CaptureState::Recording: setPhase(Phase::Recording); break;
        case CaptureState::Stopping:
        case CaptureState::Finalizing: setPhase(Phase::Finishing); break;
        default: emit changed(); break;
    }
}

void CaptureController::onOutcome(Result<capture::CaptureOutcome> outcome) {
    join();
    service_.reset();
    setPhase(Phase::Idle);
    if (!outcome) {
        emit failed(QString::fromStdString(outcome.error().userMessage));
        return;
    }
    const auto& result = outcome.value();
    switch (result.state) {
        case CaptureState::Completed: emit saved(result.session, game_); break;
        case CaptureState::Canceled:
            emit ended(result.stopReason == StopReason::ArmTimeout ? tr("The game did not start in time. Nothing was recorded.")
                                                                   : tr("Capture canceled. Nothing was recorded."));
            break;
        case CaptureState::Discarded: emit ended(tr("The recording was discarded.")); break;
        default:
            emit failed(result.error ? QString::fromStdString(result.error->userMessage)
                                     : tr("The recording could not be completed."));
    }
}

void CaptureController::stop() {
    if (phase_ == Phase::Starting) {
        stopRequested_ = true;
        return;
    }
    if (service_) (void)service_->stop(StopReason::UserStop);
}

void CaptureController::discard() {
    if (phase_ == Phase::Starting) {   // nothing is recorded yet: calling it off is the same thing
        stopRequested_ = true;
        return;
    }
    if (service_) (void)service_->discard();
}

void CaptureController::attach(std::uint32_t pid) {
    if (service_) (void)service_->attach(pid);
}

std::vector<ProcessIdentity> CaptureController::candidates() const {
    return service_ ? service_->ambiguousCandidates() : std::vector<ProcessIdentity>{};
}

}  // namespace ludoris::desktop
