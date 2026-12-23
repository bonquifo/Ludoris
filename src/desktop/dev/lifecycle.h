#pragma once
// Developer builds only (LUDORIS_DEV_TOOLS): drives one capture through the real interface. It clicks the same buttons a
// player would; tools\ui-lifecycle.ps1 starts the test renderer and checks from outside what reaches the screen.
#include <QString>

class QApplication;

namespace ludoris::desktop {
class CaptureController;
class MainWindow;
}

namespace ludoris::desktop::dev {

// Arms from the capture screen, records for `seconds` once the game appears, then uses the tray's "Stop & review".
// Writes armed, recording (marker files), tray-recording.png, report.png and result.json into `outputDirectory`.
// With `closeInstead` the recording is ended by closing the window and choosing "Stop & save" (close-dialog.png), after
// which Ludoris must exit by itself.
// With `watch` (the "Watch for game launches" setting is already on) nothing is clicked and no window is shown: the
// recording has to start when the game runs, end when it exits, and not start again.
int runLifecycle(QApplication& app, MainWindow& window, CaptureController& capture, const QString& outputDirectory, int seconds,
                 bool closeInstead, bool watch);

}  // namespace ludoris::desktop::dev
