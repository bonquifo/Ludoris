#include "screenshots.h"

#include "application/game_profile.h"

#include "../add_game_page.h"
#include "../conditions_dialog.h"
#include "../drawer.h"
#include "../hardware_page.h"
#include "../library_page.h"
#include "../main_window.h"
#include "../overlay.h"
#include "../profile_pages.h"
#include "../tray.h"
#include "application/estimate.h"
#include "application/sessions.h"

#include <QAbstractButton>
#include <QAbstractItemView>
#include <QApplication>
#include <QComboBox>
#include <QFile>
#include <QHeaderView>
#include <QImage>
#include <QLineEdit>
#include <QScrollArea>
#include <QScrollBar>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFrame>
#include <QLabel>
#include <QStringList>
#include <QThread>

#include <memory>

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

// Every control a mouse can use must be reachable with Tab and have a name a screen reader can say.
void audit(const QWidget& window, const QString& screen, QStringList& out) {
    int controls = 0;
    for (auto* widget : window.findChildren<QWidget*>()) {
        const bool button = qobject_cast<QAbstractButton*>(widget) != nullptr;
        if (!(button || qobject_cast<QLineEdit*>(widget) || qobject_cast<QComboBox*>(widget) ||
              qobject_cast<QAbstractItemView*>(widget) || (widget->focusPolicy() & Qt::TabFocus)))
            continue;
        if (!widget->isVisibleTo(&window) || !widget->isEnabled()) continue;
        if (qobject_cast<QScrollArea*>(widget) && !qobject_cast<QAbstractItemView*>(widget)) continue;
        if (qobject_cast<QScrollBar*>(widget) || qobject_cast<QHeaderView*>(widget) || widget->focusProxy()) continue;
        if (widget->parentWidget() && qobject_cast<QLineEdit*>(widget->parentWidget())) continue;   // the clear button
        ++controls;
        QString name = widget->accessibleName();
        if (name.isEmpty())
            if (const auto* b = qobject_cast<QAbstractButton*>(widget)) name = b->text().trimmed();
        const QString what = QStringLiteral("%1 '%2'").arg(widget->metaObject()->className(), name);
        if (!(widget->focusPolicy() & Qt::TabFocus)) out << screen + ": not reachable with Tab: " + what;
        if (name.isEmpty()) out << screen + ": unnamed: " + what;
    }
    out << QStringLiteral("%1: %2 controls checked").arg(screen).arg(controls);
}

}  // namespace

int renderScreenshots(QApplication&, MainWindow& window, const QString& outputDirectory) {
    if (!QDir().mkpath(outputDirectory)) return 1;
    const QDir out(outputDirectory);
    window.setAttribute(Qt::WA_DontShowOnScreen);
    // For checking small windows: LUDORIS_DEV_WINDOW=1040x640.
    const QStringList size = qEnvironmentVariable("LUDORIS_DEV_WINDOW").split('x');
    if (size.size() == 2) {
        window.setMinimumSize(0, 0);
        window.resize(size[0].toInt(), size[1].toInt());
    }
    window.show();
    auto* banner = new QLabel(QStringLiteral("DEV DATA"), &window);
    banner->setStyleSheet("background:#ffb270;color:#1b1306;font-weight:700;padding:2px 8px;border-radius:4px;");
    banner->adjustSize();
    banner->move(560, 17);
    banner->show();

    if (size.size() == 2) qInfo("window %d x %d (content needs %d wide)", window.width(), window.height(), window.minimumSizeHint().width());
    int failures = 0;
    QStringList accessibility;
    const auto shot = [&](const QString& name) {
        settle();
        audit(window, name, accessibility);
        banner->raise();
        if (size.size() == 2)
            qInfo("%s: window %d x %d, content needs %d x %d", qUtf8Printable(name), window.width(), window.height(),
                  window.minimumSizeHint().width(), window.minimumSizeHint().height());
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
            window.showHowItWorks();
            settle(3000);
            shot("21-how-it-works");
            window.showLibrary();
        }
    }
    // Each inspected game's profile and code pages (memory, file loading, game loop), for the code analysis results.
    if (const auto all = application::loadLibrary(*window.libraryStore(), {}, application::systemNow())) {
        int number = 24;
        for (const auto& card : all.value().games) {
            const auto view = application::loadGameProfile(*window.libraryStore(), card.id, application::systemNow());
            if (!view || !view.value().inspected) continue;
            const QString name = QString::number(number++) + "-" + QString::fromStdString(card.name);
            window.chooseGame(card.id);
            window.showProfile();
            settle(2000);
            shot(name + "-profile");
            window.showStructure();
            for (const int area : {1, 2, 5}) {
                window.structure().select(area);
                shot(name + "-area" + QString::number(area));
            }
            window.showLibrary();
        }
    }
    window.showHardware();
    settle(8000);
    shot("05-hardware");
    window.showAddGame();
    shot("03-add-game");
    {
        Destination preferences;
        preferences.screen = Screen::Preferences;
        window.go(preferences);
        settle(2000);
        shot("14-preferences");
    }

    // The performance screens, for the first game that has recordings.
    const auto library = application::loadLibrary(*window.libraryStore(), {}, application::systemNow());
    std::optional<GameId> game;
    std::vector<SessionId> runs;   // newest first
    if (library) {
        for (const auto& card : library.value().games) {
            const auto history = application::loadHistory(*window.libraryStore(), card.id, application::systemNow());
            if (!history || history.value().runs == 0) continue;
            game = card.id;
            for (const auto& group : history.value().groups)
                for (const auto& run : group.runs) runs.push_back(run.id);
            break;
        }
    }
    if (!game) {
        QFile partial(out.filePath("accessibility.txt"));
        if (partial.open(QIODevice::WriteOnly)) partial.write(accessibility.join('\n').toUtf8() + '\n');
        return 1;
    }

    const auto page = [&](Screen screen, const QString& name, int milliseconds = 4000,
                          const std::optional<SessionId>& session = std::nullopt,
                          const std::optional<SessionId>& other = std::nullopt) {
        Destination d;
        d.screen = screen;
        d.game = game;
        d.session = session;
        d.other = other;
        window.go(d);
        settle(milliseconds);
        shot(name);
    };
    page(Screen::Estimate, "06-estimate");
    page(Screen::Capture, "07-capture-setup", 15000);
    page(Screen::Limited, "13-limited", 1000);
    page(Screen::Sessions, "15-history");
    if (!runs.empty()) {
        page(Screen::Report, "09-report", 6000, runs.front());
        page(Screen::Trace, "10-trace", 6000, runs.front());
        page(Screen::Findings, "11-findings", 6000, runs.front());
    }
    if (runs.size() > 1) page(Screen::Retest, "17-retest", 6000, runs[1], runs[0]);
    page(Screen::Compare, "12-compare");

    TestConditions stated;
    if (const auto last = application::lastConditions(*window.libraryStore(), *game)) stated = last.value();
    ConditionsDialog dialog(stated, &window);
    dialog.setAttribute(Qt::WA_DontShowOnScreen);
    dialog.show();
    settle();
    if (!dialog.grab().save(out.filePath("21-conditions.png"))) ++failures;
    audit(dialog, QStringLiteral("21-conditions"), accessibility);
    dialog.hide();

    std::unique_ptr<QFrame> panel(window.tray().makePanel());
    panel->setAttribute(Qt::WA_DontShowOnScreen);
    panel->show();
    panel->adjustSize();
    settle();
    if (!panel->grab().save(out.filePath("08-tray.png"))) ++failures;
    audit(*panel, QStringLiteral("08-tray"), accessibility);

    // The in-game readout over a plain dark backdrop, standing in for a game; the second shows it with no frames arriving.
    const auto readout = [&](const std::optional<double>& fps, const std::optional<double>& frameMs, const QString& name) {
        window.overlay().setAttribute(Qt::WA_DontShowOnScreen);
        window.overlay().preview(fps, frameMs, 754);
        settle();
        QImage picture(window.overlay().size(), QImage::Format_ARGB32_Premultiplied);
        picture.fill(QColor(0x20, 0x24, 0x2c));
        window.overlay().render(&picture, {}, {}, QWidget::DrawChildren);
        if (!picture.save(out.filePath(name + ".png"))) ++failures;
        window.overlay().hide();
    };
    readout(143.6, 6.96, QStringLiteral("22-readout"));
    readout(std::nullopt, std::nullopt, QStringLiteral("23-readout-no-frames"));
    QFile report(out.filePath("accessibility.txt"));
    if (report.open(QIODevice::WriteOnly)) report.write(accessibility.join('\n').toUtf8() + '\n');
    return failures == 0 ? 0 : 1;
}

}  // namespace ludoris::desktop::dev
