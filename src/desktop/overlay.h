#pragma once
// The optional in-game readout: frame rate, frame time and recording time in a corner of the game window. It is an
// ordinary window of Ludoris's own that stays above the game, lets every click through and never takes the focus.
// Nothing is put into the game. It cannot appear over an exclusive fullscreen game.
#include "capture_controller.h"

#include <QString>
#include <QTimer>
#include <QWidget>

namespace ludoris::desktop {

class Overlay : public QWidget {
    Q_OBJECT
public:
    enum class Corner { TopLeft, TopRight, BottomLeft, BottomRight };
    static Corner cornerFromName(const std::string& name);

    Overlay(AppController& controller, CaptureController& capture);

    // What it would draw for this reading, without placing or showing it (developer screenshots).
    void preview(std::optional<double> fps, std::optional<double> frameMs, double seconds,
                 std::optional<double> shownFps = std::nullopt, const std::string& rate = "drawn");

protected:
    void paintEvent(QPaintEvent*) override;

private:
    // Shows, places or hides it. Visible only while a recording that asked for it runs and the game is in view.
    void update_();

    AppController& controller_;
    CaptureController& capture_;
    QTimer timer_;
    QString rate_, detail_;
};

}  // namespace ludoris::desktop
