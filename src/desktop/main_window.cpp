#include "main_window.h"

#include "how_pages.h"

#include "add_game_page.h"
#include "application/game_identity.h"
#include "application/protection_policy.h"
#include "application/temporary.h"
#include "capture/session_finalizer.h"
#include "capture_page.h"
#include "estimate_pages.h"
#include "performance_pages.h"
#include "preferences_page.h"
#include "tray.h"
#include "auto_capture.h"
#include "overlay.h"
#include "drawer.h"
#include "hardware_page.h"
#include "library_page.h"
#include "profile_pages.h"
#include "theme.h"
#include "widgets.h"

#include <QButtonGroup>
#include <QApplication>
#include <QCloseEvent>
#include <QHBoxLayout>
#include <QMessageBox>
#include <algorithm>
#include <QScreen>
#include <QStackedWidget>
#include <QVBoxLayout>

#include <windows.h>

#include <dwmapi.h>
#include <windowsx.h>

namespace ludoris::desktop {

namespace {
constexpr int kTopBar = 56;
}

MainWindow::MainWindow(AppController& controller, CaptureController& capture) : controller_(controller), capture_(capture) {
    setObjectName("window");
    setAttribute(Qt::WA_StyledBackground);
    setWindowTitle(QStringLiteral("Ludoris"));
    setWindowIcon(theme::mark());
    // Our own title bar, but a normal window underneath: resize borders, snapping, shadow and rounded corners stay.
    setWindowFlags(Qt::Window | Qt::FramelessWindowHint);
    const auto handle = reinterpret_cast<HWND>(winId());
    SetWindowLongPtrW(handle, GWL_STYLE,
                      GetWindowLongPtrW(handle, GWL_STYLE) | WS_THICKFRAME | WS_CAPTION | WS_MINIMIZEBOX | WS_MAXIMIZEBOX);
    SetWindowPos(handle, nullptr, 0, 0, 0, 0, SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    const BOOL dark = TRUE;
    DwmSetWindowAttribute(handle, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof dark);

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);
    root->addWidget(makeTopBar());

    auto* body = new QHBoxLayout;
    body->setSpacing(0);
    body->addWidget(makeSideNav());
    pages_ = new QStackedWidget;
    library_ = new LibraryPage(controller_);
    addGame_ = new AddGamePage(controller_);
    pages_->addWidget(library_);
    pages_->addWidget(addGame_);
    profile_ = new ProfilePage(controller_);
    structure_ = new StructurePage;
    pages_->addWidget(profile_);
    pages_->addWidget(structure_);
    howItWorks_ = new HowItWorksPage(controller_);
    pages_->addWidget(howItWorks_);
    hardware_ = new HardwarePage(controller_);
    pages_->addWidget(hardware_);
    capturePage_ = new CapturePage(controller_, capture_);
    history_ = new HistoryPage(controller_);
    report_ = new ReportPage(controller_);
    trace_ = new TracePage(controller_);
    findings_ = new FindingsPage(controller_);
    retest_ = new RetestPage(controller_);
    estimate_ = new EstimatePage(controller_);
    compare_ = new ComparePage(controller_);
    preferences_ = new PreferencesPage(controller_, capture_);
    for (Page* page : std::initializer_list<Page*>{capturePage_, history_, report_, trace_, findings_, retest_, estimate_,
                                                   compare_, preferences_}) {
        pages_->addWidget(page);
        connectPage(page);
    }
    auto* content = new QVBoxLayout;
    content->setSpacing(0);
    content->addWidget(makeOfferBar());
    content->addWidget(pages_, 1);
    body->addLayout(content, 1);
    root->addLayout(body, 1);

    drawer_ = new Drawer(controller_, pages_);

    connect(library_, &LibraryPage::addGameRequested, this, &MainWindow::showAddGame);
    connect(library_, &LibraryPage::gameActivated, this, [this](const application::GameCard& game) {
        chooseGame(game.id);
        drawer_->open(game);
    });
    connect(drawer_, &Drawer::profileRequested, this, &MainWindow::showProfile);
    connect(profile_, &ProfilePage::libraryRequested, this, &MainWindow::showLibrary);
    connect(profile_, &ProfilePage::libraryChanged, library_, &LibraryPage::reload);
    connect(profile_, &ProfilePage::structureRequested, this, &MainWindow::showStructure);
    connect(profile_, &ProfilePage::toolsRequested, this, [this] {
        Destination preferences;
        preferences.screen = Screen::Preferences;
        go(preferences);
    });
    connect(profile_, &ProfilePage::loaded, structure_, &StructurePage::show);
    connect(structure_, &StructurePage::backRequested, this, &MainWindow::showProfile);
    connect(profile_, &ProfilePage::howItWorksRequested, this, &MainWindow::showHowItWorks);
    connect(howItWorks_, &HowItWorksPage::backRequested, this, &MainWindow::showProfile);
    connect(howItWorks_, &HowItWorksPage::captureRequested, this, [this] {
        Destination capture;
        capture.screen = Screen::Capture;
        go(capture);
    });
    connect(hardware_, &HardwarePage::adapterChosen, this, &MainWindow::loadGraphicsName);
    connect(drawer_, &Drawer::closed, library_, &LibraryPage::focusGame);
    connect(drawer_, &Drawer::libraryChanged, library_, &LibraryPage::reload);
    connect(addGame_, &AddGamePage::canceled, this, &MainWindow::showLibrary);
    connect(addGame_, &AddGamePage::finished, this, [this](const GameId& game) {
        library_->reload();
        chooseGame(game);
        showProfile();
    });

    const auto screenWithGame = [this](Screen screen) {
        Destination d;
        d.screen = screen;
        go(d);
    };
    connect(library_, &LibraryPage::historyRequested, this, [screenWithGame] { screenWithGame(Screen::Sessions); });
    connect(library_, &LibraryPage::loaded, this, [this] {
        // Screens reached from the navigation describe the last opened game, or the most recent one.
        if (game_) return;
        application::LibraryRequest request;
        const auto view = application::loadLibrary(controller_.store(), request, application::systemNow());
        if (view && !view.value().games.empty()) game_ = view.value().games.front().id;
    });
    connect(drawer_, &Drawer::reportRequested, this, [this](const SessionId& session) {
        Destination d;
        d.screen = Screen::Report;
        d.session = session;
        go(d);
    });
    connect(profile_, &ProfilePage::estimateRequested, this, [screenWithGame] { screenWithGame(Screen::Estimate); });
    connect(profile_, &ProfilePage::hardwareRequested, this, &MainWindow::showHardware);
    connect(profile_, &ProfilePage::captureRequested, this, [screenWithGame] { screenWithGame(Screen::Capture); });
    connect(hardware_, &HardwarePage::estimateRequested, this, [screenWithGame] { screenWithGame(Screen::Estimate); });
    connect(hardware_, &HardwarePage::compareRequested, this, [screenWithGame] { screenWithGame(Screen::Compare); });

    tray_ = std::make_unique<Tray>(capture_);
    connect(tray_.get(), &Tray::openRequested, this, &MainWindow::reveal);
    connect(tray_.get(), &Tray::reviewRequested, this, [this] {
        reviewRequested_ = true;
        capture_.stop();
    });
    connect(tray_.get(), &Tray::quitRequested, this, &MainWindow::quit);
    connect(&capture_, &CaptureController::changed, this, &MainWindow::updateCaptureState);
    connect(&capture_, &CaptureController::saved, this, &MainWindow::finishCapture);
    connect(&capture_, &CaptureController::failed, this, [this] {
        // A player waiting for Ludoris to close must see why it did not.
        if (quitWhenSaved_) reveal();
        quitWhenSaved_ = false;
    });
    connect(&capture_, &CaptureController::ended, this, [this] {
        if (quitWhenSaved_) QCoreApplication::exit(0);
    });
    overlay_ = std::make_unique<Overlay>(controller_, capture_);
    watch_ = new AutoCapture(controller_, capture_, this);
    connect(watch_, &AutoCapture::offerChanged, this, &MainWindow::showOffer);
    connect(watch_, &AutoCapture::offerNotice, this, [this] { tray_->notifyOffer(); });
    connect(watch_, &AutoCapture::offerAnswered, this, &MainWindow::showOfferResult);
    connect(watch_, &AutoCapture::libraryChanged, library_, &LibraryPage::reload);
    connect(tray_.get(), &Tray::offerAccepted, watch_, &AutoCapture::acceptOffer);
    connect(tray_.get(), &Tray::offerRefused, watch_, &AutoCapture::refuseOffer);
    connect(preferences_, &PreferencesPage::watchChanged, this, &MainWindow::setWatching);
    connect(&capture_, &CaptureController::changed, this, [this] { tray_->setWatching(watch_->enabled(), watch_->problem()); });
    // Leftovers of an earlier run: cut-off captures are reconciled and temporary recordings removed.
    AppController* c = &controller_;
    controller_.run(
        [c] {
            (void)capture::reconcileStaging(c->store());
            return application::removeTemporary(c->store());
        },
        [this](Result<int>) {
            library_->reload();
            // Watching starts after that, so it never meets the leftovers of an earlier capture.
            setWatching(controller_.flag("background.watch_for_games"));
        });

    // Official titles, launchers and covers for games not looked at yet.
    controller_.run(
        [c] {
            application::refreshOutdatedInspections(c->store());
            return application::identifyPending(c->store(), application::systemIdentitySources());
        },
                    [this](Result<int> changed) {
                        if (changed && changed.value() > 0) library_->reload();
                    });

    // Never larger than the screen: at 150 % a 1920 x 1080 display offers only 1280 x 680 to a window.
    const QRect available = screen()->availableGeometry();
    setMinimumSize(std::min(1040, available.width()), std::min(640, available.height()));
    resize(std::min(1360, available.width()), std::min(790, available.height()));
    // Nothing starts with the focus ring; the first Tab moves into the window.
    setFocusPolicy(Qt::StrongFocus);
    setFocus();
    showLibrary();
    loadGraphicsName();
}

QWidget* MainWindow::makeTopBar() {
    auto* bar = new QWidget;
    bar->setObjectName("topBar");
    bar->setAttribute(Qt::WA_StyledBackground);
    bar->setFixedHeight(kTopBar);
    auto* row = new QHBoxLayout(bar);
    row->setContentsMargins(21, 0, 8, 0);
    row->setSpacing(11);
    auto* logo = new QLabel;
    logo->setPixmap(theme::mark().pixmap(QSize(29, 29), devicePixelRatioF()));
    row->addWidget(logo);
    auto* brand = makeLabel(QStringLiteral("LUDORIS"), "brand");
    brand->setFixedWidth(150);
    row->addWidget(brand);
    row->addSpacing(9);
    row->addWidget(makeLabel(tr("Workspace"), "secondary"));
    row->addSpacing(10);
    row->addWidget(makeLabel(QStringLiteral("/"), "secondary"));
    row->addSpacing(10);
    crumb_ = makeLabel({}, "h3");
    row->addWidget(crumb_);
    row->addStretch();
    row->addWidget(makeIcon("gpu", theme::kSecondary, 22));
    row->addSpacing(8);
    gpu_ = makeLabel({}, "secondary");
    gpu_->setAccessibleName(tr("Graphics card"));
    row->addWidget(gpu_);
    row->addSpacing(16);

    const auto windowButton = [this, row](const char* icon, const QString& name) {
        auto* button = makeButton({}, "ghost", icon);
        button->setAccessibleName(name);
        button->setToolTip(name);
        button->setFixedSize(38, 36);
        button->setCursor(Qt::ArrowCursor);
        row->addWidget(button);
        return button;
    };
    connect(windowButton("min", tr("Minimize")), &QPushButton::clicked, this, &QWidget::showMinimized);
    connect(windowButton("max", tr("Maximize")), &QPushButton::clicked, this,
            [this] { isMaximized() ? showNormal() : showMaximized(); });
    connect(windowButton("close", tr("Close")), &QPushButton::clicked, this, &QWidget::close);
    return bar;
}

QWidget* MainWindow::makeSideNav() {
    auto* nav = new QWidget;
    nav->setObjectName("sideNav");
    nav->setAttribute(Qt::WA_StyledBackground);
    nav->setFixedWidth(210);
    auto* column = new QVBoxLayout(nav);
    column->setContentsMargins(13, 22, 13, 15);
    column->setSpacing(5);
    auto* workspace = makeLabel(tr("WORKSPACE"), "eyebrow");
    workspace->setContentsMargins(14, 6, 14, 9);
    column->addWidget(workspace);

    auto* group = new QButtonGroup(this);
    const auto entry = [column, group](const char* icon, const QString& text) {
        auto* button = makeButton(text, "nav");
        button->setIcon(theme::icon(icon, QColor(0xb9, 0xc0, 0xc6)));
        button->setIconSize({20, 20});
        button->setCheckable(true);
        group->addButton(button);
        column->addWidget(button);
        return button;
    };
    gamesNav_ = entry("games", tr("My games"));
    connect(gamesNav_, &QPushButton::clicked, this, &MainWindow::showLibrary);
    profileNav_ = entry("scan", tr("Game profile"));
    connect(profileNav_, &QPushButton::clicked, this, &MainWindow::showProfile);
    hardwareNav_ = entry("chip", tr("My hardware"));
    connect(hardwareNav_, &QPushButton::clicked, this, &MainWindow::showHardware);
    column->addSpacing(17);
    auto* performance = makeLabel(tr("PERFORMANCE"), "eyebrow");
    performance->setContentsMargins(14, 6, 14, 9);
    column->addWidget(performance);
    const auto reach = [this](QPushButton* button, Screen screen) {
        connect(button, &QPushButton::clicked, this, [this, screen] {
            Destination d;
            d.screen = screen;
            go(d);
        });
    };
    captureNav_ = entry("ring", tr("Capture"));
    reach(captureNav_, Screen::Capture);
    sessionsNav_ = entry("clock", tr("Sessions"));
    reach(sessionsNav_, Screen::Sessions);
    compareNav_ = entry("compare", tr("Compare"));
    reach(compareNav_, Screen::Compare);

    column->addStretch();
    preferencesNav_ = entry("tune", tr("Preferences"));
    reach(preferencesNav_, Screen::Preferences);
    column->addWidget(makeRule());
    auto* capture = new QHBoxLayout;
    capture->setContentsMargins(14, 12, 12, 2);
    capture->setSpacing(12);
    captureDot_ = makeLabel(QStringLiteral("\u25CF"), "note");
    captureText_ = makeLabel(tr("Capture off"), "note");
    capture->addWidget(captureDot_);
    capture->addWidget(captureText_);
    capture->addStretch();
    column->addLayout(capture);
    return nav;
}

QWidget* MainWindow::makeOfferBar() {
    offerBar_ = new QWidget;
    auto* around = new QVBoxLayout(offerBar_);
    around->setContentsMargins(20, 14, 20, 0);
    auto* panel = makePanel();
    around->addWidget(panel);
    auto* row = new QHBoxLayout(panel);
    row->setContentsMargins(20, 12, 20, 12);
    row->setSpacing(12);
    offerText_ = makeLabel({}, "secondary", true);
    row->addWidget(offerText_, 1);
    offerAdd_ = makeButton(tr("Add and record"), "primary");
    offerRefuse_ = makeButton(tr("Not a game"));
    offerClose_ = makeButton(tr("Close"));
    row->addWidget(offerAdd_);
    row->addWidget(offerRefuse_);
    row->addWidget(offerClose_);
    connect(offerAdd_, &QPushButton::clicked, this, [this] { watch_->acceptOffer(); });
    connect(offerRefuse_, &QPushButton::clicked, this, [this] { watch_->refuseOffer(); });
    connect(offerClose_, &QPushButton::clicked, offerBar_, &QWidget::hide);
    offerBar_->hide();
    return offerBar_;
}

void MainWindow::showOffer() {
    const auto& offer = watch_->offer();
    const QString name = offer ? QString::fromStdWString(offer->program.stem().wstring()) : QString();
    tray_->setOffer(name);
    if (offer) {
        offerText_->setText(tr("%1 ran full screen and is not in your library.\n%2")
                                .arg(name, QString::fromStdWString(offer->program.wstring())));
    }
    offerAdd_->setVisible(offer.has_value());
    offerRefuse_->setVisible(offer.has_value());
    offerClose_->setVisible(!offer.has_value());
    offerBar_->setVisible(offer.has_value());
}

void MainWindow::showOfferResult(const QString& message) {
    offerText_->setText(message);
    offerAdd_->hide();
    offerRefuse_->hide();
    offerClose_->show();
    offerBar_->show();
}

void MainWindow::showPage(QWidget* page, const QString& crumb, QPushButton* nav) {
    drawer_->hide();
    pages_->setCurrentWidget(page);
    crumb_->setText(crumb);
    nav->setChecked(true);
}

void MainWindow::showLibrary() { showPage(library_, tr("Game library"), gamesNav_); }

void MainWindow::showAddGame() {
    addGame_->reset();
    showPage(addGame_, tr("Add a game"), gamesNav_);
}

void MainWindow::openPath(const QString& path) {
    showAddGame();
    addGame_->selectPath(path);
    reveal();
}

void MainWindow::chooseGame(const GameId& game) { game_ = game; }

void MainWindow::showProfile() {
    profile_->setGame(game_);
    showPage(profile_, tr("File inspection"), profileNav_);
}

void MainWindow::showStructure() { showPage(structure_, tr("Structure and evidence"), profileNav_); }

void MainWindow::showHowItWorks() {
    howItWorks_->setGame(game_);
    showPage(howItWorks_, tr("How this game works"), profileNav_);
}

void MainWindow::showHardware() {
    hardware_->setGame(game_);
    showPage(hardware_, tr("Hardware profile"), hardwareNav_);
}

void MainWindow::loadGraphicsName() {
    const std::string preferred = controller_.preference("hardware.selected_adapter", "");
    controller_.run(
        [hardware = controller_.hardware()] { return hardware->listAdapters(); },
        [this, preferred](Result<std::vector<GpuInfo>> adapters) {
            QString name = tr("No NVIDIA graphics");
            if (adapters) {
                for (const auto& gpu : adapters.value()) {
                    if (!gpu.isNvidia) continue;
                    name = QString::fromStdString(gpu.name);
                    if (name.startsWith("NVIDIA ")) name.remove(0, 7);
                    if (gpu.adapterKey == preferred) break;
                }
            }
            gpu_->setText(name);
        });
}

bool MainWindow::nativeEvent(const QByteArray& type, void* message, qintptr* result) {
    // On WM_ENDSESSION Windows is signing out or shutting down: the recording is saved while there is still time.
    const auto* msg = static_cast<MSG*>(message);
    if (msg->message == WM_ENDSESSION && msg->wParam) capture_.shutdown();
    if (msg->message == WM_NCCALCSIZE && msg->wParam) {
        // The whole window is client area. Maximized, Windows pushes the resize frame off screen: take it back.
        if (IsZoomed(msg->hwnd)) {
            const UINT dpi = GetDpiForWindow(msg->hwnd);
            const int frame = GetSystemMetricsForDpi(SM_CXSIZEFRAME, dpi) + GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
            InflateRect(&reinterpret_cast<NCCALCSIZE_PARAMS*>(msg->lParam)->rgrc[0], -frame, -frame);
        }
        *result = 0;
        return true;
    }
    if (msg->message == WM_NCHITTEST) {
        POINT point{GET_X_LPARAM(msg->lParam), GET_Y_LPARAM(msg->lParam)};
        ScreenToClient(msg->hwnd, &point);
        RECT client{};
        GetClientRect(msg->hwnd, &client);
        const int border = MulDiv(6, static_cast<int>(GetDpiForWindow(msg->hwnd)), 96);
        if (!IsZoomed(msg->hwnd)) {
            const bool left = point.x < border, right = point.x >= client.right - border;
            const bool top = point.y < border, bottom = point.y >= client.bottom - border;
            const LRESULT edge = top ? (left ? HTTOPLEFT : right ? HTTOPRIGHT : HTTOP)
                                 : bottom ? (left ? HTBOTTOMLEFT : right ? HTBOTTOMRIGHT : HTBOTTOM)
                                 : left ? HTLEFT
                                 : right ? HTRIGHT
                                         : HTNOWHERE;
            if (edge != HTNOWHERE) {
                *result = edge;
                return true;
            }
        }
        const QPoint logical = QPointF(point.x / devicePixelRatioF(), point.y / devicePixelRatioF()).toPoint();
        if (logical.y() < kTopBar) {
            const auto* child = childAt(logical);
            *result = child && child->inherits("QAbstractButton") ? HTCLIENT : HTCAPTION;
            return true;
        }
    }
    return QWidget::nativeEvent(type, message, result);
}

MainWindow::~MainWindow() = default;

void MainWindow::connectPage(Page* page) { connect(page, &Page::navigate, this, &MainWindow::go); }

void MainWindow::go(const Destination& d) {
    if (d.game) chooseGame(*d.game);
    if (d.session && d.screen != Screen::Retest) session_ = d.session;
    switch (d.screen) {
        case Screen::Library: showLibrary(); break;
        case Screen::AddGame: showAddGame(); break;
        case Screen::Profile: showProfile(); break;
        case Screen::Hardware: showHardware(); break;
        case Screen::Estimate:
            estimate_->open(game_, d.conditions);
            showPage(estimate_, tr("Before you play"), profileNav_);
            break;
        case Screen::Capture:
            showPage(capturePage_, tr("Capture setup"), captureNav_);
            capturePage_->open(game_, d.conditions);
            break;
        case Screen::Limited:
            showPage(capturePage_, tr("Limited mode"), captureNav_);
            capturePage_->open(game_, std::nullopt);
            capturePage_->showLimited();
            break;
        case Screen::Sessions:
            history_->open(game_);
            showPage(history_, tr("Session history"), sessionsNav_);
            break;
        case Screen::Report:
            report_->open(session_);
            showPage(report_, tr("Session report"), sessionsNav_);
            break;
        case Screen::Trace:
            trace_->open(session_, d.seconds);
            showPage(trace_, tr("Trace inspector"), sessionsNav_);
            break;
        case Screen::Findings:
            findings_->open(session_);
            showPage(findings_, tr("Findings and retest"), sessionsNav_);
            break;
        case Screen::Retest:
            if (d.session) baseline_ = d.session;
            if (d.other) candidate_ = d.other;
            retest_->open(baseline_, candidate_);
            showPage(retest_, tr("Retest comparison"), sessionsNav_);
            break;
        case Screen::Compare:
            compare_->open(game_);
            showPage(compare_, tr("Compare builds"), compareNav_);
            break;
        case Screen::Preferences:
            preferences_->open();
            showPage(preferences_, tr("Privacy and overhead"), preferencesNav_);
            break;
    }
}

void MainWindow::reveal() {
    if (isMinimized()) showNormal();
    else show();
    if (capture_.phase() != CaptureController::Phase::Recording) {
        raise();
        activateWindow();
    }
}

void MainWindow::setWatching(bool on) {
    watch_->setEnabled(on);
    tray_->setWatching(on, watch_->problem());
    captureText_->clear();   // the footer's idle text depends on it
    updateCaptureState();
}

bool MainWindow::staysInTray() {
    return controller_.flag("background.run_after_close") || controller_.flag("background.watch_for_games");
}

void MainWindow::updateCaptureState() {
    using Phase = CaptureController::Phase;
    const Phase phase = capture_.phase();
    const QString text = phase == Phase::Recording ? tr("Recording") : phase == Phase::Armed ? tr("Waiting for game")
                         : phase == Phase::Starting ? tr("Arming") : phase == Phase::Finishing ? tr("Saving")
                         : watch_ && watch_->enabled() ? tr("Watching for games") : tr("Capture off");
    const QColor dot = phase == Phase::Recording ? theme::kLime : phase == Phase::Armed || phase == Phase::Starting ? theme::kBlue
                       : phase == Phase::Finishing ? theme::kViolet : theme::kSecondary;
    if (captureText_->text() == text) return;
    captureText_->setText(text);
    captureDot_->setStyleSheet(QStringLiteral("color:%1;").arg(dot.name()));
    // Out of the way while the player plays; the tray icon stays.
    if (phase == Phase::Armed && controller_.flag("background.minimize_during_capture")) hide();
}

void MainWindow::finishCapture(const SessionId& session, const GameId& game) {
    if (!controller_.flag("privacy.save_summaries"))
        (void)application::markTemporary(controller_.store(), session);
    chooseGame(game);
    session_ = session;
    library_->reload();
    if (quitWhenSaved_) {
        (void)application::removeTemporary(controller_.store());
        QCoreApplication::exit(0);
        return;
    }
    Destination d;
    d.screen = Screen::Report;
    d.session = session;
    go(d);
    // The window comes forward only when the player asked to review; otherwise the report waits behind the tray icon.
    if (reviewRequested_) reveal();
    reviewRequested_ = false;
}

void MainWindow::confirmEndCapture() {
    QMessageBox box(this);
    box.setWindowTitle(tr("A capture is running"));
    box.setText(tr("A capture is running for %1.").arg(capture_.gameName()));
    box.setInformativeText(tr("What should happen to it?"));
    auto* save = box.addButton(tr("Stop && save"), QMessageBox::AcceptRole);
    auto* discard = box.addButton(tr("Discard"), QMessageBox::DestructiveRole);
    auto* tray = box.addButton(tr("Minimize to tray"), QMessageBox::ActionRole);
    auto* cancel = box.addButton(QMessageBox::Cancel);
    box.setDefaultButton(cancel);
    box.exec();
    if (box.clickedButton() == tray) {
        hide();
    } else if (box.clickedButton() == save || box.clickedButton() == discard) {
        quitWhenSaved_ = true;
        if (box.clickedButton() == save) capture_.stop();
        else capture_.discard();
        hide();
    }
}

void MainWindow::quit() {
    if (capture_.active()) {
        confirmEndCapture();
        return;
    }
    (void)application::removeTemporary(controller_.store());
    QCoreApplication::exit(0);
}

void MainWindow::closeEvent(QCloseEvent* event) {
    event->ignore();
    if (capture_.active()) {
        if (staysInTray()) hide();
        else confirmEndCapture();
    } else if (staysInTray()) {
        hide();
    } else {
        quit();
    }
}

}  // namespace ludoris::desktop
