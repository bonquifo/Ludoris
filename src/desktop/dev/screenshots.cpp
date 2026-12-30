#include "screenshots.h"

#include "application/game_profile.h"

#include "../add_game_page.h"
#include "../conditions_dialog.h"
#include "../flow_view.h"
#include "../game_page.h"
#include "../hardware_page.h"
#include "../library_page.h"
#include "../main_window.h"
#include "../overlay.h"
#include "../pc3d/pc_view.h"
#include "../profile_pages.h"
#include "../tray.h"
#include "application/estimate.h"
#include "application/flow.h"
#include "application/sessions.h"

#include <QAbstractButton>
#include <QAbstractItemView>
#include <QAccessible>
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

// Example machines, to look at the drawing in shapes this PC does not have.
application::PcModel exampleMachine(const QString& shape) {
    using application::PcComponent;
    using application::PcKind;
    using application::PcLinkKind;
    application::PcModel m;
    const bool laptop = shape == "laptop";
    m.formFactor = laptop ? "laptop" : "desktop";
    const auto add = [&m](const std::string& id, PcKind kind, const std::string& title, std::vector<std::string> lines) {
        PcComponent c;
        c.id = id;
        c.kind = kind;
        c.title = title;
        c.lines = std::move(lines);
        c.source = "example";
        m.components.push_back(std::move(c));
    };
    const int cards = shape == "two-cards" ? 2 : 1;
    const bool integrated = shape != "two-cards" && shape != "missing";
    const int memorySlots = shape == "laptop" ? 2 : shape == "many-drives" ? 8 : 4;
    const int drives = shape == "many-drives" ? 7 : shape == "laptop" ? 1 : 2;
    const int screens = shape == "many-drives" ? 5 : shape == "two-cards" ? 3 : shape == "laptop" ? 2 : 1;
    add("board", PcKind::Board, laptop ? "Laptop mainboard" : "Mainboard", {"Example board"});
    add("cpu", PcKind::Processor, "AMD Ryzen 7 7800X3D 8-Core Processor", {"8 cores, 16 threads", "96 MB L3 cache"});
    for (int i = 0; i < memorySlots; ++i) {
        const bool filled = shape == "many-drives" || i < 2;
        add("mem" + std::to_string(i), PcKind::MemorySlot, filled ? "16 GB DDR5 memory" : "Empty memory slot",
            filled ? std::vector<std::string>{"6000 MT/s"} : std::vector<std::string>{});
        m.components.back().empty = !filled;
        if (filled) m.links.push_back({m.components.back().id, "cpu", PcLinkKind::Memory, "DDR5 6000 MT/s"});
    }
    for (int i = 0; i < cards; ++i) {
        const std::string id = "gpu" + std::to_string(i);
        add(id, PcKind::Graphics, i == 0 ? "NVIDIA GeForce RTX 4080" : "NVIDIA GeForce RTX 3060",
            {"16 GB video memory", "Up to PCIe 4.0 x16"});
        m.components.back().usedForRecording = i == 0;
        if (shape != "missing") m.components.back().fans = i == 0 ? 3 : 2;
        if (i == 1) m.components.back().warning = "Running on 4 of 16 PCIe lanes";
        m.links.push_back({id, "cpu", PcLinkKind::Pcie, i == 1 ? "PCIe 4.0 x4" : "PCIe 4.0 x16"});
    }
    if (integrated) {
        add("gpu" + std::to_string(cards), PcKind::Graphics, "AMD Radeon Graphics", {"Built into the processor"});
        m.components.back().integrated = true;
    }
    for (int i = 0; i < drives; ++i) {
        const std::string id = "drive" + std::to_string(i);
        const bool nvme = i < 2;
        add(id, PcKind::Drive, nvme ? "Example NVMe 2 TB" : "Example SATA 4 TB", {nvme ? "2 TB NVMe SSD" : "4 TB SATA HDD"});
        m.components.back().holdsGame = i == 0;
        m.links.push_back({id, nvme ? "cpu" : "board", nvme ? PcLinkKind::Pcie : PcLinkKind::Sata, nvme ? "PCIe 4.0 x4" : "SATA"});
    }
    for (int i = 0; i < screens; ++i) {
        const std::string id = "display" + std::to_string(i);
        add(id, PcKind::Display, laptop && i == 0 ? "Built-in screen" : "Example monitor", {"2560 \u00D7 1440 at 165 Hz"});
        m.links.push_back({i == 1 && integrated ? "gpu" + std::to_string(cards) : "gpu0", id, PcLinkKind::Display,
                           laptop && i == 0 ? "internal" : "DisplayPort"});
    }
    if (shape == "missing") {
        auto& drive = m.components[m.components.size() - 2];
        drive.status = MetricStatus::Ambiguous;
        drive.reason = "Windows did not say which drive holds this volume";
    }
    return m;
}

// Brings the system flow of the page on screen into view; false when there is none.
bool showFlow(const QWidget& window) {
    for (auto* flow : window.findChildren<FlowPanel*>()) {
        if (!flow->isVisibleTo(&window)) continue;
        for (QWidget* up = flow->parentWidget(); up; up = up->parentWidget())
            if (auto* area = qobject_cast<QScrollArea*>(up)) {
                area->verticalScrollBar()->setValue(flow->mapTo(area->widget(), QPoint(0, 0)).y() - 8);
                return true;
            }
    }
    return false;
}

// One real recording's figures, changed into a case this PC does not produce on request.
application::FlowView exampleFlow(application::FlowView view, const QString& shape) {
    const auto value = [&view](const char* part, const char* id, double average, double maximum) {
        for (auto& p : view.parts) {
            if (p.id != part) continue;
            for (auto& v : p.values) {
                if (v.id != id) continue;
                v.average = average;
                v.maximum = maximum;
                v.status = MetricStatus::Ok;
            }
        }
    };
    view.marks.clear();
    if (shape == "cpu-bound") {
        value("gpu", "gpu.util", 46, 61);
        value("cpu", "cpu.cores", 6.4, 7.9);
        value("cpu", "cpu.busiest_thread", 98, 100);
        view.paceBy = "cpu";
        view.paceText = "The processor set the pace (possible)";
        view.marks.push_back({"cpu", "cpu.thread", "", "warning", "possible", "One thread of the game was busy nearly all the time"});
    } else if (shape == "storage-stall") {
        value("disk", "disk.read", 2.1e9, 3.4e9);
        value("disk", "disk.queue", 14, 61);
        view.paceBy = "not_determined";
        view.paceText = "What set the pace could not be determined";
        view.marks.push_back({"disk", "storage.stall", "", "warning", "possible", "Frames stalled while the drive was busy"});
    } else {   // no-nvml: nothing from NVIDIA's library
        view.paceBy = "not_determined";
        view.paceText = "What set the pace could not be determined";
        for (auto& p : view.parts) {
            if (p.id != "gpu" && p.id != "pcie") continue;
            for (auto& v : p.values) {
                v.average.reset();
                v.maximum.reset();
                v.status = MetricStatus::Unsupported;
            }
        }
    }
    return view;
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
            window.chooseGame(game.value().games.front().id);
            window.showGame(GameTab::Overview);
            settle(3000);
            shot("18-game-overview");
            if (showFlow(window)) {
                settle(4000);
                shot("18-game-overview-flow");
            }
            window.showGame(GameTab::Sessions);
            settle(3000);
            shot("18-game-sessions");
            window.showGame(GameTab::Estimates);
            settle(3000);
            shot("18-game-estimates");
            window.showGame(GameTab::Settings);
            settle(3000);
            shot("18-game-settings");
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
    window.showRecent();
    settle(5000);
    shot("26-recent-sessions");
    window.showHardware();
    settle(8000);
    shot("05-hardware");
    window.hardware().drawing().selectPart(QStringLiteral("cpu"));
    emit window.hardware().drawing().partChosen(QStringLiteral("cpu"));
    shot("05-hardware-chosen");
    for (const char* shape : {"two-cards", "laptop", "many-drives", "missing"}) {
        window.hardware().drawing().setScene(pc3d::buildScene(exampleMachine(shape)));
        shot(QStringLiteral("27-drawing-") + shape);
    }
    window.hardware().showList(true);
    shot("05-hardware-list");
    window.hardware().showList(false);
    if (auto* drawing = QAccessible::queryAccessibleInterface(&window.hardware().drawing())) {
        QStringList names;
        for (int i = 0; i < drawing->childCount(); ++i)
            if (auto* part = drawing->child(i)) names << part->text(QAccessible::Name);
        accessibility << QStringLiteral("drawing: %1 parts for a screen reader: %2").arg(names.size()).arg(names.join(QStringLiteral("; ")));
    }
    {   // what one frame of the drawing costs; reading it back is included, so the frame itself takes less
        pc3d::PcView& drawing = window.hardware().drawing();
        QElapsedTimer timer;
        timer.start();
        const int frames = 100;
        for (int i = 0; i < frames; ++i) drawing.grabFramebuffer();
        accessibility << QStringLiteral("drawing: %1 ms a frame with read-back, %2 x %3")
                             .arg(static_cast<double>(timer.nsecsElapsed()) / 1e6 / frames, 0, 'f', 2)
                             .arg(drawing.width()).arg(drawing.height());
    }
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
        if (showFlow(window)) {
            settle(4000);
            shot("09-report-flow");
            for (auto* button : window.findChildren<QAbstractButton*>())
                if (button->isVisibleTo(&window) && button->text() == QStringLiteral("Power")) {
                    button->click();
                    break;
                }
            settle(1500);
            shot("09-report-power");
            for (auto* button : window.findChildren<QAbstractButton*>())
                if (button->isVisibleTo(&window) && button->text() == QStringLiteral("Data")) {
                    button->click();
                    break;
                }
            for (auto* drawing : window.findChildren<pc3d::PcView*>())
                if (drawing->isVisibleTo(&window)) drawing->stillForInspection(true);
            settle(1000);
            shot("09-report-still");
            for (auto* drawing : window.findChildren<pc3d::PcView*>()) drawing->stillForInspection(false);
            if (const auto real = application::loadFlow(*window.libraryStore(), runs.front())) {
                for (auto* panel : window.findChildren<FlowPanel*>()) {
                    if (!panel->isVisibleTo(&window)) continue;
                    for (const char* shape : {"cpu-bound", "storage-stall", "no-nvml"}) {
                        panel->showForInspection(exampleFlow(real.value(), shape));
                        settle(1500);
                        shot(QStringLiteral("28-flow-") + shape);
                    }
                }
            }
        }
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
    // Last, because no drawing tries Direct3D again after this.
    window.showHardware();
    settle(6000);
    window.hardware().drawing().failForInspection();
    shot("05-hardware-no-3d");

    readout(143.6, 6.96, QStringLiteral("22-readout"));
    readout(std::nullopt, std::nullopt, QStringLiteral("23-readout-no-frames"));
    QFile report(out.filePath("accessibility.txt"));
    if (report.open(QIODevice::WriteOnly)) report.write(accessibility.join('\n').toUtf8() + '\n');
    return failures == 0 ? 0 : 1;
}

}  // namespace ludoris::desktop::dev
