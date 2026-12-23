#pragma once
// The tray icon (screen 08). Its colour dot shows the capture state; a click opens a small panel the player asked for.
// It never opens by itself and no notification is ever sent.
#include "capture_controller.h"

#include <QObject>
#include <QPointer>
#include <QSystemTrayIcon>

#include <memory>

class QFrame;
class QLabel;
class QMenu;

namespace ludoris::desktop {

// The logo with the state dot: grey idle, blue waiting, lime recording, violet saving.
QIcon stateIcon(CaptureController::Phase phase);

class Tray : public QObject {
    Q_OBJECT
public:
    Tray(CaptureController& capture, QObject* parent = nullptr);
    ~Tray() override;

    // The panel for the current state, without showing it (used to render it in developer screenshots).
    QFrame* makePanel();

signals:
    void openRequested();
    void reviewRequested();       // "Stop & review"
    void quitRequested();

private:
    void showPanel();
    void refresh();

    CaptureController& capture_;
    QSystemTrayIcon icon_;
    std::unique_ptr<QMenu> menu_;
    QPointer<QFrame> panel_;
    QPointer<QLabel> elapsed_;
    CaptureController::Phase shown_ = CaptureController::Phase::Idle;
};

}  // namespace ludoris::desktop
