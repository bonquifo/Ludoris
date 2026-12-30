#include "capture_page.h"

#include "application/estimate.h"
#include "application/format.h"
#include "application/settings_capture.h"
#include "conditions_dialog.h"
#include "platform/text.h"
#include "storage/profile_service.h"
#include "theme.h"
#include "widgets.h"

#include <QCheckBox>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QPainter>
#include <QPointer>
#include <QVBoxLayout>

namespace ludoris::desktop {

namespace {

QVBoxLayout* panelLayout(QFrame* panel, int spacing) {
    auto* layout = new QVBoxLayout(panel);
    layout->setContentsMargins(29, 24, 29, 24);
    layout->setSpacing(spacing);
    return layout;
}

Destination to(Screen screen, const std::optional<GameId>& game = std::nullopt) {
    Destination d;
    d.screen = screen;
    d.game = game;
    return d;
}

QHBoxLayout* fact(const QString& name, const QString& value) {
    auto* line = new QHBoxLayout;
    line->setContentsMargins(0, 8, 0, 8);
    line->addWidget(makeLabel(name, "secondary"));
    line->addStretch();
    line->addWidget(makeLabel(value));
    return line;
}

// Only for a recording that has a limit; 0 means none and is worded where it is shown.
QString lengthText(int seconds) {
    return seconds % 60 == 0 ? QObject::tr("%1 min").arg(seconds / 60) : QObject::tr("%1 s").arg(seconds);
}

}  // namespace

CapturePage::CapturePage(AppController& controller, CaptureController& capture, QWidget* parent)
    : Page(tr("Set up capture"), parent), controller_(controller), capture_(capture) {
    connect(&capture_, &CaptureController::changed, this, [this] {
        if (capture_.phase() != rendered_) {
            render();
        } else if (elapsed_) {
            elapsed_->setText(qs(application::clock(static_cast<double>(capture_.status().elapsed.value) / 1e9)));
            frames_->setText(tr("%1 frames received").arg(capture_.status().framesReceived));
        }
    });
    connect(&capture_, &CaptureController::failed, this, [this](const QString& message) {
        outcome_ = message;
        render();
    });
    connect(&capture_, &CaptureController::ended, this, [this](const QString& message) {
        outcome_ = message;
        render();
    });
    connect(&capture_, &CaptureController::saved, this, [this] { outcome_.clear(); });
}

void CapturePage::open(const std::optional<GameId>& game, const std::optional<TestConditions>& conditions) {
    limited_ = false;
    askedLimited_ = false;
    outcome_.clear();
    if (capture_.active()) {
        render();
        return;
    }
    game_ = game;
    setup_.reset();
    rendered_ = CaptureController::Phase::Idle;
    elapsed_ = nullptr;
    const quint64 ticket = begin(game ? tr("Checking what can be recorded\xE2\x80\xA6") : QString());
    setTitle(tr("Set up capture"));
    if (!game) {
        showEmpty(tr("No game chosen"), tr("Add a game or open one from your library first."), tr("Go to My games"), to(Screen::Library));
        return;
    }
    AppController* c = &controller_;
    controller_.run(
        [c, id = *game, conditions]() -> Loaded<Setup> {
            Setup setup;
            setup.choices.game = id;
            storage::ProfileService profiles(c->store());
            const auto profile = profiles.get(id);
            if (!profile) return {std::nullopt, qs(profile.error().userMessage)};
            setup.gameName = profile.value().profile.displayName;
            if (profile.value().profile.selectedPath)
                setup.executable = pathToUtf8(pathFromUtf8(*profile.value().profile.selectedPath).filename());
            if (profile.value().profile.artworkRelpath) {
                const auto art = c->store().root().resolve(*profile.value().profile.artworkRelpath);
                if (art) setup.artwork = pathToUtf8(art.value().path());
            }
            if (conditions) {
                setup.choices.conditions = *conditions;
            } else {
                const auto last = application::lastConditions(c->store(), id);
                if (last) setup.choices.conditions = last.value();
            }
            setup.limits = application::captureLimits(c->store());
            setup.protection = application::planProtection(application::protectionState(c->store(), id));
            return {std::move(setup), {}};
        },
        [this, ticket](Loaded<Setup> loaded) {
            if (!current(ticket)) return;
            setStatus(loaded.error);
            if (!loaded.view) return;
            setup_ = std::move(loaded.view);
            setup_->minimize = controller_.flag("background.minimize_during_capture");
            check();
        });
}

void CapturePage::check() {
    if (!setup_) return;
    setup_->report.reset();
    setup_->problem.clear();
    render();
    AppController* c = &controller_;
    controller_.run(
        [c, choices = setup_->choices]() -> Loaded<capture::PreflightReport> {
            const auto request = application::captureRequest(c->store(), *c->hardware(), choices);
            if (!request) return {std::nullopt, qs(request.error().userMessage + " " + request.error().remediation)};
            capture::CaptureService service(application::captureDeps(c->store(), c->hardware()));
            return {service.preflight(request.value()), {}};
        },
        [this, choices = setup_->choices](Loaded<capture::PreflightReport> checked) {
            // A later change of choice makes this result stale.
            if (!setup_ || setup_->choices.game != choices.game || setup_->choices.detailedTrace != choices.detailedTrace ||
                setup_->choices.acceptedDisclosure != choices.acceptedDisclosure ||
                setup_->choices.hardwareCounters != choices.hardwareCounters || capture_.active())
                return;
            setup_->report = std::move(checked.view);
            setup_->problem = checked.error.toStdString();
            limited_ = askedLimited_ || (setup_->report && application::captureUnavailable(*setup_->report));
            render();
            emit loaded();
        });
}

void CapturePage::render() {
    rendered_ = capture_.phase();
    elapsed_ = nullptr;
    begin({});
    if (capture_.active()) renderLive();
    else if (limited_) renderLimited();
    else renderSetup();
}

void CapturePage::showLimited() {
    askedLimited_ = true;
    limited_ = true;
    render();
}

void CapturePage::renderSetup() {
    setTitle(tr("Set up capture"));
    if (!setup_) return;
    const Setup& s = *setup_;
    const std::string settings = application::fullSettingsText(s.choices.conditions);
    setSubtitle(qs(s.gameName) + " / " + (settings.empty() ? tr("settings not stated") : qs(settings)));
    addAction(tr("Back to estimate") + QStringLiteral("  \u2192"), "link", {}, to(Screen::Estimate, s.choices.game));
    if (!outcome_.isEmpty()) setStatus(outcome_);

    auto* row = new QHBoxLayout;
    row->setSpacing(23);
    auto* scope = makePanel();
    auto* list = panelLayout(scope, 10);
    auto* top = new QHBoxLayout;
    top->addWidget(makeLabel(tr("Recording scope"), "h2"));
    top->addStretch();
    top->addWidget(makeTag(tr("One game"), "good"));
    list->addLayout(top);

    auto* game = new QFrame;
    game->setStyleSheet("QFrame{background:#222b20;border:1px solid #90b65e;border-radius:8px;} "
                        "QLabel{border:none;background:transparent;}");
    auto* gameRow = new QHBoxLayout(game);
    gameRow->setContentsMargins(18, 14, 18, 14);
    gameRow->setSpacing(15);
    if (!s.artwork.empty()) {
        QPixmap art(qs(s.artwork));
        if (!art.isNull()) {
            auto* image = new QLabel;
            image->setPixmap(art.scaled(85, 55, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation).copy(0, 0, 85, 55));
            gameRow->addWidget(image);
        }
    }
    auto* names = new QVBoxLayout;
    names->setSpacing(3);
    names->addWidget(makeLabel(s.executable.empty() ? tr("Program path not saved") : qs(s.executable), "h3"));
    names->addWidget(makeLabel(tr("Waiting starts when you arm"), "note"));
    gameRow->addLayout(names, 1);
    gameRow->addWidget(makeIcon("check", theme::kLime, 22));
    list->addWidget(game);

    const auto toggle = [this, list](const QString& title, const QString& text, bool on, bool enabled, auto apply) {
        auto* line = new QHBoxLayout;
        auto* words = new QVBoxLayout;
        words->setSpacing(3);
        words->addWidget(makeLabel(title, "h3"));
        words->addWidget(makeLabel(text, "note", true));
        line->addLayout(words, 1);
        auto* control = new ToggleSwitch(title);
        control->setChecked(on);
        control->setEnabled(enabled);
        connect(control, &ToggleSwitch::toggled, this, apply);
        line->addWidget(control, 0, Qt::AlignVCenter);
        list->addLayout(line);
        list->addWidget(makeRule());
        return control;
    };
    toggle(tr("Frame timing"), tr("Record frame intervals and GPU busy time. Every recording needs it."), true, false, [](bool) {});
    toggle(tr("Hardware counters"), tr("Sample GPU, CPU, memory and disk use every %1 s.").arg(s.limits.sampleIntervalMs / 1000.0),
           s.choices.hardwareCounters, true, [this](bool on) {
               setup_->choices.hardwareCounters = on;
               check();
           });
    toggle(tr("Detailed CPU and I/O tracing"), tr("Adds overhead. Use only for short follow-up runs."), s.choices.detailedTrace, true,
           [this](bool on) {
               setup_->choices.detailedTrace = on;
               setup_->choices.acceptedDisclosure = false;
               check();
           });
    if (s.choices.detailedTrace) {
        auto* accept = new QCheckBox(tr("I understand that a detailed trace listens to the whole system and keeps only what "
                                        "belongs to this game."));
        accept->setChecked(s.choices.acceptedDisclosure);
        connect(accept, &QCheckBox::toggled, this, [this](bool on) {
            setup_->choices.acceptedDisclosure = on;
            check();
        });
        list->addWidget(accept);
    }
    toggle(tr("Stop when the game exits"), tr("The report is kept on this PC."), s.choices.stopOnExit, true,
           [this](bool on) { setup_->choices.stopOnExit = on; });
    list->addWidget(makeLabel(tr("Only performance data is saved. No screen, audio or input recording."), "note", true));
    list->addStretch();
    row->addWidget(scope, 60);

    auto* right = new QVBoxLayout;
    right->setSpacing(22);
    auto* during = makePanel();
    auto* facts = panelLayout(during, 0);
    facts->addWidget(makeLabel(tr("During play"), "h2"));
    facts->addSpacing(8);
    facts->addLayout(fact(tr("Window"), s.minimize ? tr("Minimize to tray") : tr("Stays open")));
    facts->addWidget(makeRule());
    facts->addLayout(fact(tr("In-game readout"), s.protection.readout && controller_.flag("overlay.enabled") ? tr("On") : tr("Off")));
    facts->addWidget(makeRule());
    facts->addLayout(fact(tr("Notifications"), tr("Off")));
    facts->addWidget(makeRule());
    facts->addLayout(fact(tr("Global hotkeys"), tr("Off")));
    facts->addWidget(makeRule());
    const int safety = s.choices.detailedTrace ? s.limits.detailedLimitSeconds : s.limits.recordLimitSeconds;
    facts->addLayout(fact(tr("Safety stop"), safety > 0 ? lengthText(safety) : tr("When the game closes")));
    facts->addWidget(makeRule());
    auto* change = makeButton(tr("Change test conditions"), "link");
    change->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Maximum);
    connect(change, &QPushButton::clicked, this, [this] {
        ConditionsDialog dialog(setup_->choices.conditions, this);
        if (dialog.exec() != QDialog::Accepted) return;
        setup_->choices.conditions = dialog.conditions();
        check();
    });
    facts->addSpacing(8);
    facts->addWidget(change);
    right->addWidget(during);

    auto* ready = makePanel();
    auto* column = panelLayout(ready, 10);
    const bool checking = !s.report && s.problem.empty();
    const bool canStart = s.report && s.report->canStart;
    column->addWidget(makeLabel(checking ? tr("Checking\xE2\x80\xA6") : canStart ? tr("Ready when you are") : tr("Not ready yet"), "h2"));
    column->addWidget(makeLabel(tr("Start waiting for this game, then launch it normally. Stop from the tray at any time."),
                                "secondary", true));
    if (s.protection.careful) column->addWidget(makeLabel(qs(application::protectionText(s.protection)), "note", true));
    if (!s.problem.empty()) column->addWidget(makeLabel(qs(s.problem), "error", true));
    if (s.report)
        for (const auto& item : s.report->items) {
            if (item.status == "blocked") column->addWidget(makeLabel(qs(item.disabledReason), "error", true));
            else if (item.status == "limited") column->addWidget(makeLabel(qs(item.title + ": " + item.detail), "note", true));
        }
    auto* buttons = new QHBoxLayout;
    auto* cancel = makeButton(tr("Cancel"));
    connect(cancel, &QPushButton::clicked, this, [this] { emit navigate(to(Screen::Library, game_)); });
    buttons->addWidget(cancel);
    buttons->addStretch();
    auto* arm = makeButton(tr("Arm capture"), "primary", "ring");
    arm->setEnabled(canStart);
    connect(arm, &QPushButton::clicked, this, [this] {
        outcome_.clear();
        capture_.arm(setup_->choices, qs(setup_->gameName));
    });
    buttons->addWidget(arm);
    column->addLayout(buttons);
    right->addWidget(ready);
    right->addStretch();
    row->addLayout(right, 40);
    body()->addLayout(row);
    body()->addStretch();
}

void CapturePage::renderLive() {
    const auto phase = capture_.phase();
    const bool recording = phase == CaptureController::Phase::Recording;
    setTitle(recording ? tr("Recording")
             : phase == CaptureController::Phase::Armed ? tr("Waiting for the game")
             : phase == CaptureController::Phase::Finishing ? tr("Saving the recording") : tr("Arming"));
    setSubtitle(capture_.gameName());

    auto* panel = makePanel();
    auto* layout = panelLayout(panel, 12);
    layout->addWidget(makeTag(recording ? tr("Recording") : phase == CaptureController::Phase::Armed ? tr("Armed") : tr("Working"),
                              recording ? "good" : ""));
    if (recording) {
        elapsed_ = makeLabel(qs(application::clock(static_cast<double>(capture_.status().elapsed.value) / 1e9)));
        elapsed_->setStyleSheet("font-size:48px;font-weight:600;");
        layout->addWidget(elapsed_);
        frames_ = makeLabel(tr("%1 frames received").arg(capture_.status().framesReceived), "note");
        layout->addWidget(frames_);
        const int limit = capture_.recordLimitSeconds();
        const QString until = limit <= 0 ? (capture_.stopsOnExit() ? tr("Stops when the game exits.") : tr("Records until you stop it."))
                              : capture_.stopsOnExit() ? tr("Stops when the game exits or after %1.").arg(lengthText(limit))
                                                       : tr("Stops after %1.").arg(lengthText(limit));
        layout->addWidget(makeLabel(until, "secondary", true));
    } else if (phase == CaptureController::Phase::Armed) {
        layout->addWidget(makeLabel(tr("Start the game the way you normally do. Ludoris does not start it and shows nothing over "
                                       "it."), "secondary", true));
        const auto candidates = capture_.candidates();
        if (!candidates.empty()) {
            layout->addWidget(makeLabel(tr("The game is running more than once. Choose the process to record:"), "secondary", true));
            for (const auto& process : candidates) {
                auto* pick = makeButton(tr("Process %1").arg(process.pid));
                pick->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
                connect(pick, &QPushButton::clicked, this, [this, pid = process.pid] { capture_.attach(pid); });
                layout->addWidget(pick);
            }
        }
    } else {
        layout->addWidget(makeLabel(tr("This takes a few seconds."), "secondary"));
    }

    auto* buttons = new QHBoxLayout;
    buttons->setSpacing(12);
    if (recording) {
        auto* stop = makeButton(tr("Stop & review"), "primary", "stop");
        connect(stop, &QPushButton::clicked, &capture_, &CaptureController::stop);
        buttons->addWidget(stop);
        auto* discard = makeButton(tr("Discard"));
        connect(discard, &QPushButton::clicked, &capture_, &CaptureController::discard);
        buttons->addWidget(discard);
    } else if (phase != CaptureController::Phase::Finishing) {
        auto* cancel = makeButton(tr("Cancel capture"));
        connect(cancel, &QPushButton::clicked, &capture_, &CaptureController::stop);
        buttons->addWidget(cancel);
    }
    buttons->addStretch();
    layout->addSpacing(8);
    layout->addLayout(buttons);
    body()->addWidget(panel);
    body()->addStretch();
}

void CapturePage::renderLimited() {
    setTitle(tr("Capture unavailable"));
    setSubtitle((setup_ ? qs(setup_->gameName) : tr("Selected game")) + tr(" / Compatibility check"));
    addAction(tr("Back to games") + QStringLiteral("  \u2192"), "link", {}, to(Screen::Library, game_));

    auto* row = new QHBoxLayout;
    row->setSpacing(23);
    auto* panel = makePanel();
    auto* main = panelLayout(panel, 12);
    main->addWidget(makeIcon("shield", theme::kOrange, 44));
    main->addWidget(makeLabel(tr("Keep the game undisturbed"), "h1"));
    main->addWidget(makeLabel(tr("Recording is off. You can still view hardware details and previously saved reports."),
                              "secondary", true));
    bool reasons = false;
    if (setup_ && setup_->report)
        for (const auto& item : setup_->report->items)
            if (item.status == "blocked") {
                main->addWidget(makeLabel(qs(item.title + ": " + item.disabledReason), "secondary", true));
                reasons = true;
            }
    if (!reasons) main->addWidget(makeLabel(tr("No check has reported a problem in this run of Ludoris."), "note", true));
    main->addSpacing(6);
    main->addWidget(makeRule());
    main->addLayout(fact(tr("Game process"), tr("Untouched")));
    main->addWidget(makeRule());
    main->addLayout(fact(tr("Telemetry"), tr("Stopped")));
    main->addWidget(makeRule());
    auto* buttons = new QHBoxLayout;
    auto* hardware = makeButton(tr("View hardware"), "primary", "chip");
    connect(hardware, &QPushButton::clicked, this, [this] { emit navigate(to(Screen::Hardware, game_)); });
    buttons->addWidget(hardware);
    auto* saved = makeButton(tr("Saved reports"), {}, "clock");
    connect(saved, &QPushButton::clicked, this, [this] { emit navigate(to(Screen::Sessions, game_)); });
    buttons->addWidget(saved);
    buttons->addStretch();
    main->addLayout(buttons);
    main->addStretch();
    row->addWidget(panel, 65);

    auto* right = new QVBoxLayout;
    right->setSpacing(22);
    auto* available = makePanel();
    auto* list = panelLayout(available, 12);
    list->addWidget(makeLabel(tr("Available in limited mode"), "h2"));
    for (const auto& text : {tr("Hardware snapshot"), tr("Saved session review"), tr("Offline comparison")}) {
        auto* line = new QHBoxLayout;
        line->setSpacing(14);
        line->addWidget(makeIcon("check", theme::kLime, 20));
        line->addWidget(makeLabel(text), 1);
        list->addLayout(line);
    }
    right->addWidget(available);
    auto* next = makePanel();
    auto* column = panelLayout(next, 12);
    column->addWidget(makeLabel(tr("What happens next?"), "h2"));
    column->addWidget(makeLabel(tr("No automatic retries, elevation prompts or changes to game protection settings."),
                                "secondary", true));
    auto* again = makeButton(tr("Check again"));
    again->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
    again->setEnabled(setup_.has_value());
    connect(again, &QPushButton::clicked, this, [this] {
        limited_ = false;
        check();
    });
    column->addWidget(again);
    column->addWidget(link(tr("Review preferences"), to(Screen::Preferences)));
    right->addWidget(next);
    right->addStretch();
    row->addLayout(right, 35);
    body()->addLayout(row);
    body()->addStretch();
}

}  // namespace ludoris::desktop
