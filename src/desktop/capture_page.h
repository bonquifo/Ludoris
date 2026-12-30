#pragma once
// Capture setup (screen 07), the state while armed or recording, and limited mode (screen 13).
#include "application/capture_setup.h"
#include "application/protection_policy.h"
#include "capture_controller.h"
#include "page.h"

class QVBoxLayout;

namespace ludoris::desktop {

class CapturePage : public Page {
    Q_OBJECT
public:
    CapturePage(AppController& controller, CaptureController& capture, QWidget* parent = nullptr);

    void open(const std::optional<GameId>& game, const std::optional<TestConditions>& conditions = std::nullopt);
    void showLimited();   // the limited-mode view of the last check

private:
    struct Setup {
        application::CaptureChoices choices;
        std::string gameName, executable, artwork;
        application::CaptureLimits limits;
        std::optional<capture::PreflightReport> report;
        std::string problem;          // why no request could be built
        bool minimize = true;
        application::ProtectionPlan protection;
    };

    void check();                     // runs the read-only preflight for the current choices
    void render();
    void renderSetup();
    void renderLive();
    void renderLimited();

    AppController& controller_;
    CaptureController& capture_;
    std::optional<GameId> game_;
    std::optional<Setup> setup_;
    QString outcome_;                 // how the last capture ended
    CaptureController::Phase rendered_ = CaptureController::Phase::Idle;
    class QLabel* elapsed_ = nullptr;
    class QLabel* frames_ = nullptr;
    bool limited_ = false;
    bool askedLimited_ = false;   // the player opened the limited-mode view
};

}  // namespace ludoris::desktop
