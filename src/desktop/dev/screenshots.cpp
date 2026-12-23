#include "screenshots.h"

#include "../add_game_page.h"
#include "../drawer.h"
#include "../hardware_page.h"
#include "../library_page.h"
#include "../main_window.h"
#include "../profile_pages.h"

#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QLabel>
#include <QThread>

namespace ludoris::desktop::dev {

namespace {

// Lets queued service results and layout changes arrive.
void settle(int milliseconds = 400) {
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < milliseconds) {
        QApplication::processEvents(QEventLoop::AllEvents, 50);
        QThread::msleep(10);
    }
}

}  // namespace

int renderScreenshots(QApplication&, MainWindow& window, const QString& outputDirectory) {
    if (!QDir().mkpath(outputDirectory)) return 1;
    const QDir out(outputDirectory);
    window.setAttribute(Qt::WA_DontShowOnScreen);
    window.show();
    auto* banner = new QLabel(QStringLiteral("DEV DATA"), &window);
    banner->setStyleSheet("background:#ffb270;color:#1b1306;font-weight:700;padding:2px 8px;border-radius:4px;");
    banner->adjustSize();
    banner->move(560, 17);
    banner->show();

    int failures = 0;
    const auto shot = [&](const QString& name) {
        settle();
        banner->raise();
        if (!window.grab().save(out.filePath(name + ".png"))) ++failures;
    };

    settle(2000);
    window.library().setSearch({});
    window.library().setFilter(GameFilter::All);
    window.library().setLayoutName("grid");
    shot("01-grid");
    window.library().setLayoutName("list");
    shot("02-list");
    window.library().setLayoutName("grid");
    window.library().setFilter(GameFilter::WithReports);
    shot("19-filtered");
    window.library().setFilter(GameFilter::All);
    window.library().setSearch(QStringLiteral("no such game"));
    shot("20-no-matches");
    window.library().setSearch({});
    settle();
    if (window.library().shownGames() > 0) {
        const auto game = application::loadLibrary(*window.libraryStore(), {}, application::systemNow());
        if (game && !game.value().games.empty()) {
            window.drawer().open(game.value().games.front());
            shot("18-overview");
            window.drawer().close();
            window.chooseGame(game.value().games.front().id);
            window.showProfile();
            shot("04-profile");
            window.showStructure();
            window.structure().select(1);
            shot("16-structure");
            window.showLibrary();
        }
    }
    window.showHardware();
    settle(8000);
    shot("05-hardware");
    window.showAddGame();
    shot("03-add-game");
    return failures == 0 ? 0 : 1;
}

}  // namespace ludoris::desktop::dev
