#include "tray.h"

#include "application/format.h"
#include "page.h"
#include "theme.h"
#include "widgets.h"

#include <QCursor>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QMenu>
#include <QPainter>
#include <QScreen>
#include <QVBoxLayout>

#include <algorithm>

namespace ludoris::desktop {

QIcon stateIcon(CaptureController::Phase phase) {
    QIcon out;
    for (const int size : {16, 20, 24, 32, 40, 48, 64}) {
        QPixmap pixmap(size, size);
        pixmap.fill(Qt::transparent);
        QPainter p(&pixmap);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(Qt::NoPen);
        p.setBrush(theme::kChrome);
        p.drawRoundedRect(QRectF(0, 0, size, size), size * 0.18, size * 0.18);
        theme::mark().paint(&p, QRect(size / 8, size / 8, size * 3 / 4, size * 3 / 4));
        const QColor dot = phase == CaptureController::Phase::Recording ? theme::kLime
                           : phase == CaptureController::Phase::Armed || phase == CaptureController::Phase::Starting ? theme::kBlue
                           : phase == CaptureController::Phase::Finishing ? theme::kViolet
                                                                          : QColor(0xaf, 0xb9, 0xc1);
        p.setBrush(dot);
        p.setPen(QPen(theme::kChrome, std::max(1.0, size / 16.0)));
        const double d = size * 0.42;
        p.drawEllipse(QRectF(size - d, size - d, d, d));
        out.addPixmap(pixmap);
    }
    return out;
}

namespace {

QString stateName(CaptureController::Phase phase, bool watching) {
    switch (phase) {
        case CaptureController::Phase::Idle: return watching ? QObject::tr("Watching for games") : QObject::tr("Capture off");
        case CaptureController::Phase::Starting: return QObject::tr("Arming");
        case CaptureController::Phase::Armed: return QObject::tr("Waiting for the game");
        case CaptureController::Phase::Recording: return QObject::tr("Recording");
        case CaptureController::Phase::Finishing: return QObject::tr("Saving");
    }
    return {};
}

}  // namespace

Tray::Tray(CaptureController& capture, QObject* parent) : QObject(parent), capture_(capture), menu_(std::make_unique<QMenu>()) {
    menu_->addAction(tr("Open Ludoris"), this, &Tray::openRequested);
    menu_->addAction(tr("Quit"), this, &Tray::quitRequested);
    icon_.setContextMenu(menu_.get());
    connect(&icon_, &QSystemTrayIcon::activated, this, [this](QSystemTrayIcon::ActivationReason reason) {
        if (reason == QSystemTrayIcon::Trigger) showPanel();
        else if (reason == QSystemTrayIcon::DoubleClick) emit openRequested();
    });
    connect(&capture_, &CaptureController::changed, this, &Tray::refresh);
    // Clicking the notification says yes to it.
    connect(&icon_, &QSystemTrayIcon::messageClicked, this, [this] {
        if (!offer_.isEmpty()) emit offerAccepted();
    });
    icon_.setIcon(stateIcon(capture_.phase()));
    icon_.setToolTip(tr("Ludoris \xE2\x80\x94 %1").arg(stateName(capture_.phase(), watching_)));
    icon_.show();
}

Tray::~Tray() { delete panel_.data(); }

void Tray::refresh() {
    if (capture_.phase() != shown_) {
        shown_ = capture_.phase();
        icon_.setIcon(stateIcon(shown_));
        icon_.setToolTip(tr("Ludoris \xE2\x80\x94 %1").arg(stateName(shown_, watching_)));
        if (panel_) panel_->close();   // its buttons belong to the state it was opened in
    } else if (elapsed_) {
        elapsed_->setText(qs(application::clock(static_cast<double>(capture_.status().elapsed.value) / 1e9)));
    }
}

void Tray::setWatching(bool watching, const QString& problem) {
    if (watching_ == watching && problem_ == problem) return;
    watching_ = watching;
    problem_ = problem;
    icon_.setToolTip(tr("Ludoris \xE2\x80\x94 %1").arg(stateName(capture_.phase(), watching_)));
}

void Tray::setOffer(const QString& name) {
    offer_ = name;
    if (panel_) panel_->close();   // what it offers has changed
}

void Tray::notifyOffer() {
    if (offer_.isEmpty()) return;
    icon_.showMessage(tr("Add %1 to Ludoris?").arg(offer_),
                      tr("It is running full screen and is not in your library. Click to add it and record it."),
                      stateIcon(capture_.phase()), 15000);
}

QFrame* Tray::makePanel() {
    const auto phase = capture_.phase();
    auto* panel = new QFrame;
    panel->setObjectName("panel");
    panel->setFixedWidth(460);
    auto* layout = new QVBoxLayout(panel);
    layout->setContentsMargins(27, 22, 27, 22);
    layout->setSpacing(12);

    auto* top = new QHBoxLayout;
    top->setSpacing(18);
    auto* logo = new QLabel;
    logo->setPixmap(theme::mark().pixmap(QSize(30, 30), panel->devicePixelRatioF()));
    top->addWidget(logo);
    top->addWidget(makeLabel(QStringLiteral("Ludoris"), "h2"));
    top->addStretch();
    const bool recording = phase == CaptureController::Phase::Recording;
    top->addWidget(makeTag(stateName(phase, watching_), recording ? "good" : ""));
    layout->addLayout(top);
    layout->addWidget(makeRule());

    elapsed_ = nullptr;
    if (capture_.active()) {
        layout->addWidget(makeLabel(capture_.gameName(), "h3"));
        layout->addWidget(makeLabel(tr("Performance capture"), "note"));
        if (recording) {
            elapsed_ = makeLabel(qs(application::clock(static_cast<double>(capture_.status().elapsed.value) / 1e9)));
            elapsed_->setStyleSheet("font-size:40px;font-weight:600;");
            layout->addWidget(elapsed_);
        }
        const int limit = capture_.recordLimitSeconds();
        const QString length = limit % 60 == 0 ? tr("%1 minutes").arg(limit / 60) : tr("%1 seconds").arg(limit);
        const QString until = limit <= 0 ? (capture_.stopsOnExit() ? tr("Stops on game exit") : tr("Records until you stop it"))
                              : capture_.stopsOnExit() ? tr("Stops on game exit or at %1").arg(length)
                                                       : tr("Stops at %1").arg(length);
        layout->addWidget(makeLabel(until, "note"));
        layout->addWidget(makeRule());
    } else {
        layout->addWidget(makeLabel(watching_ ? tr("Recording starts when a game in your library runs.")
                                              : tr("Nothing is being recorded or watched."), "secondary", true));
        if (watching_ && !problem_.isEmpty())
            layout->addWidget(makeLabel(tr("The last automatic recording did not start: %1").arg(problem_), "note", true));
    }
    const bool offering = !offer_.isEmpty() && !capture_.active();
    if (offering) {
        layout->addWidget(makeRule());
        layout->addWidget(makeLabel(tr("%1 ran full screen and is not in your library.").arg(offer_), "secondary", true));
    }

    auto* buttons = new QHBoxLayout;
    buttons->setSpacing(15);
    const auto add = [&](const QString& text, const QString& variant, auto action) {
        auto* button = makeButton(text, variant);
        connect(button, &QPushButton::clicked, this, [panel, action] {
            panel->close();
            action();
        });
        buttons->addWidget(button);
    };
    if (recording) {
        add(tr("Stop && review"), "primary", [this] { emit reviewRequested(); });
        add(tr("Discard"), "", [this] { capture_.discard(); });
    } else if (phase == CaptureController::Phase::Armed || phase == CaptureController::Phase::Starting) {
        add(tr("Cancel capture"), "", [this] { capture_.stop(); });
    }
    if (offering) {
        add(tr("Add and record"), "primary", [this] { emit offerAccepted(); });
        add(tr("Not a game"), "", [this] { emit offerRefused(); });
    }
    add(tr("Open Ludoris"), "", [this] { emit openRequested(); });
    buttons->addStretch();
    layout->addLayout(buttons);
    return panel;
}

void Tray::showPanel() {
    delete panel_.data();
    panel_ = makePanel();
    panel_->setWindowFlags(Qt::Popup | Qt::FramelessWindowHint);
    panel_->setAttribute(Qt::WA_DeleteOnClose);
    panel_->adjustSize();
    // Above the pointer, which is at the tray, and inside the screen.
    const QPoint at = QCursor::pos();
    const QScreen* screen = QGuiApplication::screenAt(at);
    const QRect area = screen ? screen->availableGeometry() : QGuiApplication::primaryScreen()->availableGeometry();
    panel_->move(std::clamp(at.x() - panel_->width() / 2, area.left() + 8, area.right() - panel_->width() - 8),
                 std::clamp(at.y() - panel_->height() - 12, area.top() + 8, area.bottom() - panel_->height() - 8));
    panel_->show();
}

}  // namespace ludoris::desktop
