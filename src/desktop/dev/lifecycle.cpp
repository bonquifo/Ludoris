#include "lifecycle.h"

#include "../capture_controller.h"
#include "../main_window.h"
#include "../pc3d/pc_view.h"
#include "../performance_pages.h"
#include "../tray.h"

#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFrame>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollArea>
#include <QTimer>

#include <windows.h>

#include <memory>

namespace ludoris::desktop::dev {

namespace {

double seconds(const FILETIME& a, const FILETIME& b) {
    const auto value = [](const FILETIME& t) { return (static_cast<unsigned long long>(t.dwHighDateTime) << 32) | t.dwLowDateTime; };
    return static_cast<double>(value(a) + value(b)) / 1e7;
}
double processCpu() {
    FILETIME created, exited, kernel, user;
    return GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user) ? seconds(kernel, user) : 0;
}
double threadCpu() {   // the interface runs on the calling thread
    FILETIME created, exited, kernel, user;
    return GetThreadTimes(GetCurrentThread(), &created, &exited, &kernel, &user) ? seconds(kernel, user) : 0;
}

QPushButton* button(QWidget& root, const QString& text) {
    for (auto* candidate : root.findChildren<QPushButton*>())
        if (candidate->text().trimmed() == text && !candidate->isHidden() && candidate->isEnabled()) return candidate;
    return nullptr;
}

struct Run {
    int step = 0;
    int ticks = 0;
    QElapsedTimer since;
    double process = 0, ui = 0;
    int visibleSamples = 0, samples = 0;
    QJsonObject result;
    int window = 0;             // of the report's measurements: even ones move, odd ones are still
    bool measuring = false;
    QJsonArray moving, still;
};

}  // namespace

int runLifecycle(QApplication& app, MainWindow& window, CaptureController& capture, const QString& outputDirectory, int recordSeconds,
                 bool closeInstead, bool watch) {
    if (!QDir().mkpath(outputDirectory)) return 1;
    const QDir out(outputDirectory);
    const auto mark = [out](const QString& name) {
        QFile file(out.filePath(name));
        (void)file.open(QIODevice::WriteOnly);
    };

    auto run = std::make_shared<Run>();
    run->since.start();
    QTimer timer;
    const auto finish = [&, run](const QString& error) {
        if (!error.isEmpty()) {
            run->result["error"] = error;
            window.grab().save(out.filePath("error.png"));
        }
        QFile file(out.filePath("result.json"));
        if (file.open(QIODevice::WriteOnly)) file.write(QJsonDocument(run->result).toJson());
        timer.stop();
        app.exit(error.isEmpty() ? 0 : 1);
    };
    QObject::connect(&capture, &CaptureController::failed, &app, [finish](const QString& message) { finish(message); });
    QObject::connect(&capture, &CaptureController::ended, &app, [finish](const QString& message) { finish(message); });
    const auto next = [run](int step) {
        run->step = step;
        run->since.restart();
    };

    QObject::connect(&timer, &QTimer::timeout, &app, [&, run] {
        using Phase = CaptureController::Phase;
        switch (run->step) {
            case 0: {   // let the library load, then open the capture screen
                if (run->since.elapsed() < 2000) return;
                if (watch) {   // nothing to arm: the script may start the game
                    mark("armed");
                    next(3);
                    return;
                }
                Destination d;
                d.screen = Screen::Capture;
                window.go(d);
                next(1);
                return;
            }
            case 1:
                if (auto* arm = button(window, QStringLiteral("Arm capture"))) {
                    arm->click();
                    next(2);
                } else if (run->since.elapsed() > 60000) {
                    finish(QStringLiteral("the capture screen never offered Arm capture"));
                }
                return;
            case 2:
                if (capture.phase() == Phase::Armed || capture.phase() == Phase::Recording) {
                    run->result["hiddenOnArm"] = !window.isVisible();
                    mark("armed");
                    next(3);
                } else if (run->since.elapsed() > 30000) {
                    finish(QStringLiteral("arming did not complete"));
                }
                return;
            case 3:
                if (capture.phase() == Phase::Recording) {
                    mark("recording");
                    next(watch ? 20 : 4);
                    run->process = processCpu();
                    run->ui = threadCpu();
                } else if (run->since.elapsed() > 90000) {
                    finish(QStringLiteral("the game was not picked up"));
                }
                return;
            case 4: {
                ++run->samples;
                if (window.isVisible()) ++run->visibleSamples;
                if (run->since.elapsed() < recordSeconds * 1000LL) return;
                const double wall = static_cast<double>(run->since.elapsed()) / 1000.0;
                run->result["recordingSeconds"] = wall;
                run->result["processCpuPercentOfOneCore"] = 100.0 * (processCpu() - run->process) / wall;
                run->result["uiThreadCpuPercentOfOneCore"] = 100.0 * (threadCpu() - run->ui) / wall;
                run->result["windowVisibleSamples"] = run->visibleSamples;
                run->result["samples"] = run->samples;

                if (closeInstead) {
                    // The question blocks inside close(), so the answer is scheduled first.
                    QTimer::singleShot(1500, &app, [&, out] {
                        auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
                        if (!box) return finish(QStringLiteral("closing during a capture asked nothing"));
                        box->grab().save(out.filePath("close-dialog.png"));
                        auto* save = button(*box, QStringLiteral("Stop && save"));
                        if (!save) return finish(QStringLiteral("the question offered no Stop & save"));
                        run->result["askedBeforeClosing"] = true;
                        QFile file(out.filePath("result.json"));
                        if (file.open(QIODevice::WriteOnly)) file.write(QJsonDocument(run->result).toJson());
                        save->click();
                    });
                    // From here on the window itself has to end the application.
                    QTimer::singleShot(60000, &app, [finish] { finish(QStringLiteral("Ludoris did not exit after Stop & save")); });
                    next(100);
                    window.close();
                    return;
                }

                std::unique_ptr<QFrame> panel(window.tray().makePanel());
                panel->setAttribute(Qt::WA_DontShowOnScreen);
                panel->show();
                panel->adjustSize();
                panel->grab().save(out.filePath("tray-recording.png"));
                auto* stop = button(*panel, QStringLiteral("Stop && review"));
                if (!stop) return finish(QStringLiteral("the tray panel offered no Stop & review"));
                next(5);
                stop->click();
                return;
            }
            case 20: {   // watching: the game's exit has to end the recording
                ++run->samples;
                if (window.isVisible()) ++run->visibleSamples;
                if (capture.phase() != Phase::Idle) {
                    if (run->since.elapsed() > (recordSeconds + 90) * 1000LL) finish(QStringLiteral("the recording did not end"));
                    return;
                }
                const double wall = static_cast<double>(run->since.elapsed()) / 1000.0;
                run->result["recordingSeconds"] = wall;
                run->result["processCpuPercentOfOneCore"] = 100.0 * (processCpu() - run->process) / wall;
                run->result["uiThreadCpuPercentOfOneCore"] = 100.0 * (threadCpu() - run->ui) / wall;
                run->process = processCpu();
                next(21);
                return;
            }
            case 21: {   // still watching, game gone: the idle cost, and that nothing else starts
                if (window.isVisible()) ++run->visibleSamples;
                if (capture.phase() != Phase::Idle) return finish(QStringLiteral("a second recording started"));
                if (run->since.elapsed() < 20000) return;
                run->result["watchingCpuPercentOfOneCore"] = 100.0 * (processCpu() - run->process) / (run->since.elapsed() / 1000.0);
                run->result["windowVisibleSamples"] = run->visibleSamples;
                run->result["samples"] = run->samples;
                finish({});
                return;
            }
            case 5:
                if (capture.phase() == Phase::Idle && window.isVisible()) next(6);
                else if (run->since.elapsed() > 60000) finish(QStringLiteral("the report did not open"));
                return;
            case 6:
                if (run->since.elapsed() < 6000) return;
                run->result["reportShown"] = window.report().isVisible();
                window.grab().save(out.filePath("report.png"));
                // What the moving drawing of the report costs, with it scrolled into view and the window in front.
                window.activateWindow();
                for (auto* drawing : window.findChildren<pc3d::PcView*>()) {
                    if (!drawing->isVisible()) continue;
                    for (QWidget* up = drawing->parentWidget(); up; up = up->parentWidget())
                        if (auto* area = qobject_cast<QScrollArea*>(up)) {
                            area->ensureWidgetVisible(drawing);
                            break;
                        }
                }
                next(7);
                return;
            case 7:   // what opening the report started (analysis, readings) has finished before anything is measured
                if (run->since.elapsed() < 10000) return;
                next(8);
                return;
            case 8: {   // moving and still in turn, so that whatever else the program does falls on both alike
                const bool still = run->window % 2 != 0;
                if (!run->measuring) {
                    for (auto* drawing : window.findChildren<pc3d::PcView*>()) drawing->stillForInspection(still);
                    if (run->since.elapsed() < 1000) return;
                    run->measuring = true;
                    run->process = processCpu();
                    run->since.restart();
                    return;
                }
                if (run->since.elapsed() < 10000) return;
                const double percent = 100.0 * (processCpu() - run->process) / (run->since.elapsed() / 1000.0);
                (still ? run->still : run->moving).append(percent);
                if (!still) {
                    bool animating = false;
                    for (auto* drawing : window.findChildren<pc3d::PcView*>()) animating = animating || drawing->animating();
                    run->result["drawingAnimating"] = animating;
                    run->result["windowActive"] = window.isActiveWindow();
                }
                run->measuring = false;
                run->since.restart();
                if (++run->window < 8) return;
                const auto mean = [](const QJsonArray& values) {
                    double sum = 0;
                    for (const auto& value : values) sum += value.toDouble();
                    return values.isEmpty() ? 0.0 : sum / static_cast<double>(values.size());
                };
                run->result["reportOpenCpuPercentOfOneCore"] = mean(run->moving);
                run->result["reportStillCpuPercentOfOneCore"] = mean(run->still);
                run->result["movingWindows"] = run->moving;
                run->result["stillWindows"] = run->still;
                window.grab().save(out.filePath("report-flow.png"));
                finish({});
                return;
            }
            default: return;
        }
    });
    if (!watch) window.show();
    timer.start(250);
    return app.exec();
}

}  // namespace ludoris::desktop::dev
