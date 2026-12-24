#pragma once
// The tray icon (screen 08). Its colour dot shows the capture state; a click opens a small panel the player asked for.
// It never opens by itself. The one notification is the question whether to add a game found while watching.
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

    // While watching for game launches the idle tray says so, and says why the last automatic recording did not start.
    void setWatching(bool watching, const QString& problem);
    // The program the player may add; empty when there is none. notifyOffer() shows the Windows notification for it.
    void setOffer(const QString& name);
    void notifyOffer();

signals:
    void openRequested();
    void reviewRequested();       // "Stop & review"
    void quitRequested();
    void offerAccepted();
    void offerRefused();

private:
    void showPanel();
    void refresh();

    CaptureController& capture_;
    QSystemTrayIcon icon_;
    std::unique_ptr<QMenu> menu_;
    QPointer<QFrame> panel_;
    QPointer<QLabel> elapsed_;
    CaptureController::Phase shown_ = CaptureController::Phase::Idle;
    bool watching_ = false;
    QString problem_;
    QString offer_;
};

}  // namespace ludoris::desktop
