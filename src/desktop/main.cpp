// ludoris.exe: the desktop shell over the backend services. It launches no game and, until the player arms a capture,
// monitors nothing.
#include "app_controller.h"
#include "capture_controller.h"
#include "library_page.h"
#include "main_window.h"
#include "theme.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QMessageBox>
#include <QPalette>
#include <QStyle>
#include <QTimer>

#ifdef LUDORIS_DEV_TOOLS
#include "dev/lifecycle.h"
#include "dev/screenshots.h"
#endif

int main(int argc, char* argv[]) {
    using namespace ludoris;
    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("Ludoris"));
    app.setStyle(QStringLiteral("Fusion"));
    QPalette palette = app.palette();
    palette.setColor(QPalette::Window, desktop::theme::kBg);
    palette.setColor(QPalette::Base, desktop::theme::kPanel);
    palette.setColor(QPalette::Button, desktop::theme::kPanel);
    palette.setColor(QPalette::Text, desktop::theme::kText);
    palette.setColor(QPalette::WindowText, desktop::theme::kText);
    palette.setColor(QPalette::ButtonText, desktop::theme::kText);
    palette.setColor(QPalette::PlaceholderText, QColor(0x9a, 0xa4, 0xad));
    palette.setColor(QPalette::Highlight, QColor(0x34, 0x3e, 0x30));
    app.setPalette(palette);
    app.setStyleSheet(desktop::theme::styleSheet());
    app.setFont(desktop::theme::font(15));

    QCommandLineParser parser;
    parser.addHelpOption();
    const QCommandLineOption dataDir(QStringLiteral("data-dir"), QStringLiteral("Use this data folder."), QStringLiteral("dir"));
    parser.addOption(dataDir);
    const QCommandLineOption smoke(QStringLiteral("smoke"),
                                   QStringLiteral("Open the window, load the library and exit (package check; needs --data-dir)."));
    parser.addOption(smoke);
#ifdef LUDORIS_DEV_TOOLS
    const QCommandLineOption shots(QStringLiteral("dev-screenshots"),
                                   QStringLiteral("Render each screen to PNG without showing a window (developer builds)."),
                                   QStringLiteral("outdir"));
    parser.addOption(shots);
    const QCommandLineOption lifecycle(QStringLiteral("dev-lifecycle"),
                                       QStringLiteral("Drive one capture through the interface (developer builds)."),
                                       QStringLiteral("outdir"));
    const QCommandLineOption recordSeconds(QStringLiteral("dev-record-seconds"), QStringLiteral("Length of that recording."),
                                           QStringLiteral("seconds"), QStringLiteral("20"));
    parser.addOption(lifecycle);
    parser.addOption(recordSeconds);
    const QCommandLineOption closeInstead(QStringLiteral("dev-close-while-recording"),
                                          QStringLiteral("End that recording by closing the window."));
    parser.addOption(closeInstead);
#endif
    parser.process(app);

    const std::filesystem::path root(parser.value(dataDir).toStdWString());
    if (parser.isSet(smoke) && root.empty()) {
        qCritical("--smoke needs --data-dir, so it never touches real player data.");
        return 2;
    }
#ifdef LUDORIS_DEV_TOOLS
    if ((parser.isSet(shots) || parser.isSet(lifecycle)) && root.empty()) {
        qCritical("The developer drivers need --data-dir, so real player data is never used.");
        return 2;
    }
#endif
    auto store = storage::Store::open(root);
    if (!store) {
        QMessageBox::critical(nullptr, QStringLiteral("Ludoris"), QString::fromStdString(store.error().userMessage));
        return 1;
    }
    desktop::AppController controller(std::move(store.value()));
    desktop::CaptureController capture(controller);
    desktop::MainWindow window(controller, capture);
    // Closing the window can leave Ludoris in the tray; the window decides when the app ends.
    app.setQuitOnLastWindowClosed(false);
#ifdef LUDORIS_DEV_TOOLS
    if (parser.isSet(shots)) return desktop::dev::renderScreenshots(app, window, parser.value(shots));
    if (parser.isSet(lifecycle))
        return desktop::dev::runLifecycle(app, window, capture, parser.value(lifecycle), parser.value(recordSeconds).toInt(),
                                          parser.isSet(closeInstead));
#endif
    if (parser.isSet(smoke)) {   // exit code 0: shown and loaded; 1: the library failed; 3: it never finished
        QObject::connect(&window.library(), &desktop::LibraryPage::loaded, &app,
                         [&window] { QCoreApplication::exit(window.library().failedToLoad() ? 1 : 0); });
        QTimer::singleShot(30000, &app, [] { QCoreApplication::exit(3); });
    }
    window.show();
    return app.exec();
}
