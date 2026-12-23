#include "main_window.h"

#include "add_game_page.h"
#include "drawer.h"
#include "hardware_page.h"
#include "library_page.h"
#include "profile_pages.h"
#include "theme.h"
#include "widgets.h"

#include <QButtonGroup>
#include <QHBoxLayout>
#include <QStackedWidget>
#include <QVBoxLayout>

#include <windows.h>

#include <dwmapi.h>
#include <windowsx.h>

namespace ludoris::desktop {

namespace {
constexpr int kTopBar = 56;
}

MainWindow::MainWindow(AppController& controller) : controller_(controller) {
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
    hardware_ = new HardwarePage(controller_);
    pages_->addWidget(hardware_);
    body->addWidget(pages_, 1);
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
    connect(profile_, &ProfilePage::loaded, structure_, &StructurePage::show);
    connect(structure_, &StructurePage::backRequested, this, &MainWindow::showProfile);
    connect(hardware_, &HardwarePage::adapterChosen, this, &MainWindow::loadGraphicsName);
    connect(drawer_, &Drawer::closed, library_, &LibraryPage::focusGame);
    connect(drawer_, &Drawer::libraryChanged, library_, &LibraryPage::reload);
    connect(addGame_, &AddGamePage::canceled, this, &MainWindow::showLibrary);
    connect(addGame_, &AddGamePage::finished, this, [this](const GameId& game) {
        library_->reload();
        chooseGame(game);
        showProfile();
    });

    resize(1360, 790);
    setMinimumSize(1040, 640);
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

    column->addStretch();
    column->addWidget(makeRule());
    auto* capture = new QHBoxLayout;
    capture->setContentsMargins(14, 12, 12, 2);
    capture->setSpacing(12);
    capture->addWidget(makeLabel(QStringLiteral("\u25CF"), "note"));
    capture->addWidget(makeLabel(tr("Capture off"), "note"));
    capture->addStretch();
    column->addLayout(capture);
    return nav;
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

void MainWindow::chooseGame(const GameId& game) { game_ = game; }

void MainWindow::showProfile() {
    profile_->setGame(game_);
    showPage(profile_, tr("File inspection"), profileNav_);
}

void MainWindow::showStructure() { showPage(structure_, tr("Structure and evidence"), profileNav_); }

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
    const auto* msg = static_cast<MSG*>(message);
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

}  // namespace ludoris::desktop
