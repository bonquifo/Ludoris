#pragma once
// Developer builds only (LUDORIS_DEV_TOOLS): renders the screens of an already prepared data folder to PNG files for
// comparison with the design references. Nothing is shown on screen.
#include <QString>

class QApplication;

namespace ludoris::desktop {
class MainWindow;
}

namespace ludoris::desktop::dev {

int renderScreenshots(QApplication& app, MainWindow& window, const QString& outputDirectory);

}  // namespace ludoris::desktop::dev
