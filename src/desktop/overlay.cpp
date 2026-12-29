#include "overlay.h"

#include "application/format.h"
#include "theme.h"

#include <QPainter>

#include <windows.h>
#include <dwmapi.h>

namespace ludoris::desktop {
namespace {

struct Search {
    DWORD pid = 0;
    HWND best = nullptr;
    long long area = 0;
};

BOOL CALLBACK largestWindowOf(HWND hwnd, LPARAM data) {
    auto& search = *reinterpret_cast<Search*>(data);
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    RECT r{};
    if (pid != search.pid || !IsWindowVisible(hwnd) || IsIconic(hwnd) || !GetClientRect(hwnd, &r)) return TRUE;
    const long long area = static_cast<long long>(r.right) * r.bottom;
    if (area > search.area) {
        search.area = area;
        search.best = hwnd;
    }
    return TRUE;
}

// The game's picture on the screen, when the player can see it: its main window, not minimised, with nothing else
// covering its middle. Only window positions are asked for.
std::optional<RECT> gameInView(DWORD pid) {
    Search search{pid};
    EnumWindows(largestWindowOf, reinterpret_cast<LPARAM>(&search));
    RECT client{};
    if (!search.best || !GetClientRect(search.best, &client)) return std::nullopt;
    POINT origin{0, 0};
    if (!ClientToScreen(search.best, &origin)) return std::nullopt;
    const RECT area{origin.x, origin.y, origin.x + client.right, origin.y + client.bottom};
    const HWND atMiddle = WindowFromPoint(POINT{(area.left + area.right) / 2, (area.top + area.bottom) / 2});
    DWORD owner = 0;
    if (atMiddle) GetWindowThreadProcessId(GetAncestor(atMiddle, GA_ROOT), &owner);
    if (owner != pid) return std::nullopt;
    return area;
}

}  // namespace

Overlay::Corner Overlay::cornerFromName(const std::string& name) {
    if (name == "top_right") return Corner::TopRight;
    if (name == "bottom_left") return Corner::BottomLeft;
    if (name == "bottom_right") return Corner::BottomRight;
    return Corner::TopLeft;
}

Overlay::Overlay(AppController& controller, CaptureController& capture) : controller_(controller), capture_(capture) {
    setWindowFlags(Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::WindowDoesNotAcceptFocus |
                   Qt::WindowTransparentForInput);
    setAttribute(Qt::WA_TranslucentBackground);
    setAttribute(Qt::WA_ShowWithoutActivating);
    setWindowTitle(tr("Ludoris readout"));
    setFixedSize(132, 58);
    timer_.setInterval(250);
    connect(&timer_, &QTimer::timeout, this, &Overlay::update_);
    connect(&capture_, &CaptureController::changed, this, [this] {
        const bool wanted = capture_.phase() == CaptureController::Phase::Recording && capture_.showsOverlay();
        if (wanted && !timer_.isActive()) {
            timer_.start();
            update_();
        } else if (!wanted && timer_.isActive()) {
            timer_.stop();
            hide();
        }
    });
}

void Overlay::preview(std::optional<double> fps, std::optional<double> frameMs, double seconds,
                      std::optional<double> shownFps, const std::string& rate) {
    const QString dash = QString::fromUtf8(application::kDash);
    const auto text = [&](const std::optional<double>& value) { return value ? QString::number(qRound(*value)) : dash; };
    const bool both = rate == "both";
    rate_ = both ? text(fps) + QString::fromUtf8(" / ") + text(shownFps) : text(rate == "shown" ? shownFps : fps);
    setFixedWidth(both ? 186 : 132);
    detail_ = (frameMs ? QString::number(*frameMs, 'f', 1) : dash) + tr(" ms   ") +
              QString::fromStdString(application::clock(seconds));
    update();
}

void Overlay::update_() {
    const CaptureStatus& status = capture_.status();
    const auto area = status.process ? gameInView(status.process->pid) : std::nullopt;
    if (!area) {
        hide();
        return;
    }
    preview(status.liveFps, status.liveFrameMs, static_cast<double>(status.elapsed.value) / 1e9, status.liveShownFps,
            controller_.preference("overlay.rate", "drawn"));
    const auto corner = cornerFromName(controller_.preference("overlay.corner", "top_left"));
    const HWND self = reinterpret_cast<HWND>(winId());
    if (!isVisible()) show();
    RECT own{};
    GetWindowRect(self, &own);   // physical pixels, as the game's rectangle is
    const LONG width = own.right - own.left, height = own.bottom - own.top;
    const LONG margin = 12;
    const bool right = corner == Corner::TopRight || corner == Corner::BottomRight;
    const bool bottom = corner == Corner::BottomLeft || corner == Corner::BottomRight;
    // Placing it again each time also keeps it above a game that has just made itself topmost.
    SetWindowPos(self, HWND_TOPMOST, right ? area->right - width - margin : area->left + margin,
                 bottom ? area->bottom - height - margin : area->top + margin, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE);
}

void Overlay::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(0x10, 0x13, 0x16, 205));
    p.drawRoundedRect(rect(), 8, 8);
    p.setBrush(theme::kLime);
    p.drawEllipse(QRectF(width() - 17, 9, 8, 8));   // recording
    p.setPen(theme::kText);
    p.setFont(theme::font(26, QFont::DemiBold));
    const QRectF top(10, 2, width() - 20, 34);
    p.drawText(top, Qt::AlignLeft | Qt::AlignVCenter, rate_);
    const double used = QFontMetricsF(p.font()).horizontalAdvance(rate_);
    p.setFont(theme::font(12));
    p.setPen(theme::kSecondary);
    p.drawText(top.adjusted(used + 5, 7, 0, 0), Qt::AlignLeft | Qt::AlignVCenter, tr("FPS"));
    p.drawText(QRectF(10, 36, width() - 20, 18), Qt::AlignLeft | Qt::AlignVCenter, detail_);
}

}  // namespace ludoris::desktop
