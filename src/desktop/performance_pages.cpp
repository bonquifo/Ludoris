#include "performance_pages.h"

#include "flow_view.h"

#include "how_pages.h"

#include "analysis/compare/comparison_service.h"
#include "analysis/report/report_service.h"
#include "analysis/services/session_service.h"
#include "application/format.h"
#include "application/game_analysis.h"
#include "charts.h"
#include "platform/text.h"
#include "theme.h"
#include "widgets.h"

#include <QFileDialog>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QMenu>
#include <QMessageBox>
#include <QScrollArea>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <memory>

namespace ludoris::desktop {

namespace {

using application::number;

QString dashed(const std::optional<double>& value, int decimals = 1) { return qs(number(value, decimals)); }

QVBoxLayout* panelLayout(QFrame* panel, int spacing = 0) {
    auto* layout = new QVBoxLayout(panel);
    layout->setContentsMargins(29, 24, 29, 24);
    layout->setSpacing(spacing);
    return layout;
}

QLabel* coloured(QLabel* label, const QColor& color, int pixels, int weight = QFont::Normal) {
    label->setStyleSheet(QStringLiteral("color:%1;font-size:%2px;font-weight:%3;")
                             .arg(color.name()).arg(pixels).arg(weight >= QFont::DemiBold ? 600 : 400));
    return label;
}

// "56.2" large with "FPS" small beside it.
QHBoxLayout* figure(const QString& value, const QString& unit) {
    auto* row = new QHBoxLayout;
    row->setSpacing(6);
    row->addWidget(coloured(makeLabel(value), theme::kText, 36, QFont::DemiBold), 0, Qt::AlignBottom);
    auto* small = makeLabel(unit, "secondary");
    small->setContentsMargins(0, 0, 0, 7);
    row->addWidget(small, 0, Qt::AlignBottom);
    row->addStretch();
    return row;
}

Destination to(Screen screen, const std::optional<GameId>& game = std::nullopt, const std::optional<SessionId>& session = std::nullopt) {
    Destination d;
    d.screen = screen;
    d.game = game;
    d.session = session;
    return d;
}

}  // namespace

// ---- history ----

HistoryPage::HistoryPage(AppController& controller, QWidget* parent) : Page(tr("Saved sessions"), parent), controller_(controller) {}

void HistoryPage::open(const std::optional<GameId>& game) {
    game_ = game;
    const quint64 ticket = begin(game ? tr("Loading sessions\xE2\x80\xA6") : QString());
    if (!game) {
        showEmpty(tr("No game chosen"), tr("Add a game or open one from your library to see its recordings."), tr("Go to My games"),
                  to(Screen::Library));
        return;
    }
    AppController* c = &controller_;
    controller_.run([c, id = *game] { return loadedFrom(application::loadHistory(c->store(), id, application::systemNow())); },
                    [this, ticket](Loaded<application::HistoryView> loaded) {
                        if (!current(ticket)) return;
                        setStatus(loaded.error);
                        if (loaded.view) show(*loaded.view);
                        emit this->loaded();
                    });
}

void HistoryPage::show(const application::HistoryView& view) {
    setSubtitle(qs(view.gameName) + tr(" / Local reports on this PC"));
    addAction(tr("New capture"), "primary", "ring", to(Screen::Capture, view.game));
    if (view.runs == 0) {
        showEmpty(tr("No recordings yet"), tr("Record a normal session of this game and it will be listed here."), tr("Set up a capture"),
                  to(Screen::Capture, view.game));
        return;
    }
    for (const auto& group : view.groups) {
        auto* panel = makePanel();
        auto* layout = panelLayout(panel, 0);
        auto* top = new QHBoxLayout;
        top->addWidget(makeLabel(qs(group.title), "h2"));
        top->addStretch();
        top->addWidget(makeTag(group.runs.size() == 1 ? tr("1 run") : tr("%1 runs").arg(group.runs.size())));
        layout->addLayout(top);
        layout->addSpacing(20);

        auto* grid = new QGridLayout;
        grid->setHorizontalSpacing(18);
        grid->setVerticalSpacing(0);
        const int stretches[] = {31, 20, 20, 20, 0, 0, 0};
        for (int i = 0; i < 7; ++i) grid->setColumnStretch(i, stretches[i]);
        const QStringList headings{tr("RUN"), tr("DURATION"), tr("AVG FPS"), tr("1% LOW"), tr("REPORT"), tr("IN ANALYSIS")};
        for (int i = 0; i < headings.size(); ++i) grid->addWidget(makeLabel(headings[i], "eyebrow"), 0, i);
        int row = 1;
        for (const auto& run : group.runs) {
            grid->addWidget(makeRule(), row++, 0, 1, 7);
            auto* names = new QVBoxLayout;
            names->setContentsMargins(0, 13, 0, 13);
            names->setSpacing(2);
            names->addWidget(makeLabel(qs(run.title), "h3"));
            names->addWidget(makeLabel(qs(run.subtitle), "note"));
            grid->addLayout(names, row, 0);
            grid->addWidget(makeLabel(qs(run.duration)), row, 1);
            grid->addWidget(makeLabel(dashed(run.avgFps), "h3"), row, 2);
            grid->addWidget(makeLabel(dashed(run.onePercentLowFps)), row, 3);

            Destination action = to(Screen::Report, view.game, run.id);
            QString text = tr("Review");
            if (run.role == application::RunRole::Retest && run.compareWith) {
                action = to(Screen::Retest, view.game, run.compareWith);
                action.other = run.id;
                text = tr("Compare");
            } else if (run.role == application::RunRole::FollowUp) {
                action.screen = Screen::Trace;
                text = tr("Inspect");
            }
            auto* open = link(text, action);
            open->setAccessibleName(text + " " + qs(run.title) + " " + qs(run.subtitle));
            grid->addWidget(open, row, 4, Qt::AlignLeft | Qt::AlignVCenter);

            auto* more = makeButton(QStringLiteral("\u22EF"), "ghost");
            more->setAccessibleName(tr("More actions for %1 %2").arg(qs(run.title), qs(run.subtitle)));
            connect(more, &QPushButton::clicked, this, [this, more, view = view.game, id = run.id] {
                QMenu menu;
                menu.addAction(tr("Open report"), this, [this, view, id] { emit navigate(to(Screen::Report, view, id)); });
                menu.addAction(tr("Inspect timeline"), this, [this, view, id] { emit navigate(to(Screen::Trace, view, id)); });
                menu.addAction(tr("Export\xE2\x80\xA6"), this, [this, id] {
                    exportSessionDialog(this, controller_, id, [this](const QString& text) { setStatus(text); });
                });
                menu.addSeparator();
                menu.addAction(tr("Delete\xE2\x80\xA6"), this, [this, id] {
                    confirmRemoveSession(this, controller_, id, [this](const QString& error) {
                        this->open(game_);
                        if (!error.isEmpty()) setStatus(error);
                    });
                });
                menu.exec(more->mapToGlobal(QPoint(0, more->height())));
            });
            grid->addWidget(more, row, 6, Qt::AlignRight | Qt::AlignVCenter);
            // Only finished recordings are part of the game analysis.
            if (run.completed) {
                auto* included = new ToggleSwitch(tr("%1 %2 is part of the game analysis").arg(qs(run.title), qs(run.subtitle)));
                included->setChecked(run.included);
                included->setToolTip(tr("Off leaves this recording out of the game analysis."));
                connect(included, &QAbstractButton::toggled, this, [this, id = run.id](bool on) {
                    const auto saved = application::setIncludedInAnalysis(controller_.store(), id, on);
                    if (!saved) setStatus(qs(saved.error().userMessage));
                });
                grid->addWidget(included, row, 5, Qt::AlignLeft | Qt::AlignVCenter);
            }
            ++row;
        }
        layout->addLayout(grid);
        body()->addWidget(panel);
    }

    auto* bottom = new QHBoxLayout;
    bottom->setSpacing(23);
    const auto note = [this, bottom](const QString& title, const QString& text, const QString& action, const Destination& d) {
        auto* panel = makePanel();
        auto* layout = panelLayout(panel, 9);
        layout->addWidget(makeLabel(title, "h2"));
        layout->addWidget(makeLabel(text, "secondary", true));
        if (!action.isEmpty()) layout->addWidget(link(action, d));
        layout->addStretch();
        bottom->addWidget(panel, 1);
    };
    if (view.latestRetest) {
        Destination d = to(Screen::Retest, view.game, view.latestRetest->first);
        d.other = view.latestRetest->second;
        note(tr("Comparable runs"), tr("Compare the baseline and retest. Detailed traces use extra counters and stay out of the "
                                       "comparison."), tr("View retest"), d);
    } else {
        note(tr("Comparable runs"), tr("Record the same route again with one setting changed to see what that setting does."),
             {}, {});
    }
    note(tr("Local storage"),
         tr("Saved summaries and selected events stay on this PC. Raw trace retention is %1.")
             .arg(view.retainRaw ? tr("on") : tr("off")),
         tr("Review retention"), to(Screen::Preferences));
    body()->addLayout(bottom);
    body()->addStretch();
}

void exportSessionDialog(QWidget* parent, AppController& controller, const SessionId& session,
                         const std::function<void(const QString&)>& status) {
    QString chosen;
    const QString path = QFileDialog::getSaveFileName(parent, HistoryPage::tr("Export session report"), QString(),
                                                      HistoryPage::tr("Web page (*.html);;JSON (*.json);;CSV (*.csv)"), &chosen);
    if (path.isEmpty()) return;
    const auto format = path.endsWith(".json", Qt::CaseInsensitive) ? analysis::ExportFormat::Json
                        : path.endsWith(".csv", Qt::CaseInsensitive) ? analysis::ExportFormat::Csv
                                                                     : analysis::ExportFormat::Html;
    const bool includePaths = controller.flag("privacy.include_paths_in_exports");
    status(HistoryPage::tr("Exporting\xE2\x80\xA6"));
    AppController* c = &controller;
    controller.run(
        [c, session, format, includePaths, file = std::filesystem::path(path.toStdWString())] {
            analysis::ReportService reports(c->store(), storage::RedactionContext::fromEnvironment(includePaths));
            if (auto observed = application::sessionTraits(c->store(), session))
                reports.attach("howItWorks", application::traitItemsJson(observed.value()));
            const auto result = reports.exportSession(session, format, file);
            return result ? std::string() : result.error().userMessage;
        },
        [status, path](std::string error) {
            status(error.empty() ? HistoryPage::tr("Saved %1").arg(QFileInfo(path).fileName()) : qs(error));
        });
}

void confirmRemoveSession(QWidget* parent, AppController& controller, const SessionId& session,
                          const std::function<void(const QString&)>& removed) {
    if (QMessageBox::question(parent, HistoryPage::tr("Delete session"),
                              HistoryPage::tr("Delete this recording and its analysis from this PC? This cannot be undone."),
                              QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Yes)
        return;
    AppController* c = &controller;
    controller.run(
        [c, session] {
            analysis::SessionService sessions(c->store());
            const auto result = sessions.remove(session);
            return result ? std::string() : result.error().userMessage;
        },
        [removed](std::string error) { removed(qs(error)); });
}

// ---- report ----

ReportPage::ReportPage(AppController& controller, QWidget* parent) : Page(tr("Session report"), parent), controller_(controller) {}

void ReportPage::open(const std::optional<SessionId>& session, const std::optional<std::string>& rule) {
    rule_ = rule;
    const quint64 ticket = begin(session ? tr("Reading the recording\xE2\x80\xA6") : QString());
    if (!session) {
        showEmpty(tr("No session chosen"), tr("Open a recording from session history."), tr("Go to Sessions"), to(Screen::Sessions));
        return;
    }
    AppController* c = &controller_;
    controller_.load(Lane::Screens,
                    [c, id = *session](storage::Store& reader) {
                        (void)analysis::ensureAnalyzed(c->store(), id, &reader);
                        return loadedFrom(application::loadReport(reader, id));
                    },
                    [this, ticket](Loaded<application::ReportView> loaded) {
                        if (!current(ticket)) return;
                        setStatus(loaded.error);
                        if (loaded.view) show(*loaded.view);
                        emit this->loaded();
                    });
}

void ReportPage::show(const application::ReportView& view) {
    setSubtitle(qs(view.subtitle));
    addAction(tr("All sessions"), "", "clock", to(Screen::Sessions, view.game));
    addAction(tr("Inspect timeline"), "", "trace", to(Screen::Trace, view.game, view.session));
    addAction(tr("View findings"), "primary", "search", to(Screen::Findings, view.game, view.session));

    // The game page's numbers come from every recording; these are this one's.
    body()->addWidget(makeLabel(tr("THIS RECORDING"), "eyebrow"));
    auto* tiles = makePanel();
    auto* tileRow = new QHBoxLayout(tiles);
    tileRow->setContentsMargins(0, 0, 0, 0);
    tileRow->setSpacing(0);
    const auto tile = [tileRow](const QString& title, const QString& value, const QString& unit) {
        if (tileRow->count()) {
            auto* divider = new QFrame;
            divider->setFixedWidth(1);
            divider->setStyleSheet("background:#303539;");
            tileRow->addWidget(divider);
        }
        auto* box = new QWidget;
        box->setObjectName("bare");
        box->setAccessibleName(title + " " + value + " " + unit);
        auto* layout = new QVBoxLayout(box);
        layout->setContentsMargins(28, 22, 20, 20);
        layout->setSpacing(10);
        layout->addWidget(makeLabel(title, "secondary"));
        layout->addLayout(figure(value, unit));
        tileRow->addWidget(box, 1);
    };
    tile(tr("Frames drawn"), dashed(view.avgFps), tr("FPS"));
    tile(tr("Shown on screen"), dashed(view.shownFps), tr("FPS"));
    tile(tr("1% low"), dashed(view.onePercentLowFps), tr("FPS"));
    tile(tr("99th percentile"), dashed(view.p99Ms), tr("ms"));
    const bool tiny = view.stallShare && *view.stallShare > 0 && *view.stallShare < 0.0001;
    tile(tr("Stall rate"),
         tiny ? QStringLiteral("<0.01")
              : dashed(view.stallShare ? std::optional<double>(*view.stallShare * 100) : std::nullopt, 2),
         tr("% of the time"));
    tile(tr("Target"), dashed(view.targetFps, 0), view.targetFps ? tr("FPS") : tr("not set"));
    body()->addWidget(tiles);

    auto* middle = new QHBoxLayout;
    middle->setSpacing(23);
    auto* chartPanel = makePanel();
    auto* chartLayout = panelLayout(chartPanel, 10);
    auto* chartTop = new QHBoxLayout;
    chartTop->addWidget(makeLabel(tr("Frame time"), "h2"));
    chartTop->addStretch();
    chartTop->addWidget(makeTag(tr("Milliseconds")));
    chartLayout->addLayout(chartTop);
    auto* frames = new FrameChart(view.chart, view.spikes, view.targetFps, view.seconds);
    connect(frames, &FrameChart::picked, this, [this, game = view.game, session = view.session](double seconds) {
        Destination d = to(Screen::Trace, game, session);
        d.seconds = seconds;
        emit navigate(d);
    });
    chartLayout->addWidget(frames, 1);
    auto* legend = new QHBoxLayout;
    legend->addWidget(makeLabel(view.targetFps ? tr("Dashed line \xC2\xB7 %1 ms target").arg(1000.0 / *view.targetFps, 0, 'f', 1)
                                               : tr("No frame rate target set"), "note"));
    legend->addStretch();
    legend->addWidget(coloured(makeLabel(view.spikes.size() == 1 ? tr("1 marked stall") : tr("%1 marked stalls").arg(view.spikes.size())),
                               view.spikes.empty() ? theme::kSecondary : theme::kOrange, 14));
    chartLayout->addLayout(legend);
    middle->addWidget(chartPanel, 70);

    auto* summary = makePanel();
    auto* column = panelLayout(summary, 8);
    column->addWidget(makeLabel(tr("Run summary"), "h2"));
    column->addSpacing(14);
    column->addWidget(makeLabel(tr("GPU busy time"), "secondary"));
    column->addLayout(figure(dashed(view.gpuBusyMedianMs), view.gpuBusyMedianMs ? tr("ms median") : tr("not reported")));
    auto* busy = new RangeBar(0, 1);
    if (view.gpuBusyShare) busy->setValue(*view.gpuBusyShare, theme::kLime);
    busy->setAccessibleName(view.gpuBusyShare ? tr("GPU busy for %1 percent of the typical frame").arg(*view.gpuBusyShare * 100, 0, 'f', 0)
                                              : tr("GPU busy share not available"));
    column->addWidget(busy);
    column->addSpacing(8);
    column->addWidget(makeRule());
    column->addSpacing(8);
    column->addWidget(makeLabel(view.vramScope.empty() ? tr("VRAM peak") : tr("VRAM peak \xC2\xB7 %1").arg(qs(view.vramScope)),
                                "secondary"));
    const auto gib = [](const std::optional<std::int64_t>& bytes) -> std::optional<double> {
        if (!bytes) return std::nullopt;
        return static_cast<double>(*bytes) / (1024.0 * 1024.0 * 1024.0);
    };
    // A small footprint is stated in MB: "0.0 GB" would read as nothing at all.
    const auto peakGib = gib(view.vramPeakBytes);
    const bool small = peakGib && *peakGib < 1.0;
    const QString unit = small ? tr("MB") : tr("GB");
    column->addLayout(figure(small ? dashed(*peakGib * 1024.0, 0) : dashed(peakGib),
                             view.vramTotalBytes ? tr("%1 of %2 GB").arg(small ? unit : QString(), dashed(gib(view.vramTotalBytes), 1)).trimmed()
                                                 : unit));
    auto* vram = new RangeBar(0, view.vramTotalBytes ? static_cast<double>(*view.vramTotalBytes) : 1);
    if (view.vramPeakBytes && view.vramTotalBytes) vram->setValue(static_cast<double>(*view.vramPeakBytes), theme::kBlue);
    column->addWidget(vram);
    column->addStretch();
    middle->addWidget(summary, 31);
    body()->addLayout(middle, 1);

    auto* headline = makePanel();
    auto* line = new QHBoxLayout(headline);
    line->setContentsMargins(29, 22, 29, 22);
    line->setSpacing(24);
    auto* words = new QVBoxLayout;
    words->setSpacing(8);
    words->addWidget(makeLabel(qs(view.headline), "h2", true));
    words->addWidget(makeLabel(qs(view.headlineText), "secondary", true));
    line->addLayout(words, 1);
    if (view.inspectSeconds) {
        Destination d = to(Screen::Trace, view.game, view.session);
        d.seconds = view.inspectSeconds;
        line->addWidget(link(tr("Inspect %1").arg(qs(application::clock(*view.inspectSeconds))), d), 0, Qt::AlignVCenter);
    }
    body()->addWidget(headline);
    if (!view.observed.empty()) {
        auto* about = makeButton(tr("What this recording showed about the game") + QStringLiteral("  \u2192"), "link");
        about->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Maximum);
        connect(about, &QPushButton::clicked, this, [this, items = view.observed] { showTraits(window(), items); });
        body()->addWidget(about);
    }
    // Where the work went in this recording.
    auto* flow = new FlowPanel(controller_);
    connect(flow, &FlowPanel::navigate, this, &ReportPage::navigate);
    body()->addWidget(flow);
    application::FlowWindow window;
    if (rule_) window = {application::FlowWindow::Kind::Finding, 0, 0, *rule_};
    flow->showRecording(view.session, window);
    if (rule_) {
        auto once = std::make_shared<QMetaObject::Connection>();
        *once = connect(flow, &FlowPanel::loaded, this, [this, flow, once] {
            disconnect(*once);
            for (QWidget* up = flow->parentWidget(); up; up = up->parentWidget())
                if (auto* area = qobject_cast<QScrollArea*>(up)) {
                    area->ensureWidgetVisible(flow, 0, 0);
                    break;
                }
        });
    }
    for (const auto& note : view.notes) body()->addWidget(makeLabel(qs(note), "note", true));
}

// ---- trace ----

TracePage::TracePage(AppController& controller, QWidget* parent) : Page(tr("Trace inspector"), parent), controller_(controller) {}

void TracePage::open(const std::optional<SessionId>& session, std::optional<double> seconds) {
    session_ = session;
    request_ = {};
    request_.centerSeconds = seconds;
    view_.reset();
    keepFocus_ = false;
    if (!session) {
        begin({});
        showEmpty(tr("No session chosen"), tr("Open a recording from session history."), tr("Go to Sessions"), to(Screen::Sessions));
        return;
    }
    load();
}

void TracePage::load() {
    // While moving around one recording the previous view stays up, so the chart does not flash.
    const quint64 ticket = view_ ? 0 : begin(tr("Reading the recording\xE2\x80\xA6"));
    AppController* c = &controller_;
    controller_.load(Lane::Screens,
                    [c, id = *session_, request = request_](storage::Store& reader) {
                        (void)analysis::ensureAnalyzed(c->store(), id, &reader);
                        return loadedFrom(application::loadTrace(reader, id, request));
                    },
                    [this, ticket, id = *session_, request = request_](Loaded<application::TraceView> loaded) {
                        if (!session_ || *session_ != id) return;
                        if (ticket && !current(ticket)) return;
                        if (request.centerSeconds != request_.centerSeconds || request.spanSeconds != request_.spanSeconds ||
                            request.selectedSeconds != request_.selectedSeconds)
                            return;
                        if (loaded.view) show(*loaded.view);
                        else setStatus(loaded.error);
                        emit this->loaded();
                    });
}

void TracePage::show(const application::TraceView& view) {
    begin({});
    view_ = view;
    setSubtitle(qs(view.subtitle));
    addAction(tr("Session report"), "", "back", to(Screen::Report, view.game, view.session));
    addAction(tr("Review findings"), "primary", "search", to(Screen::Findings, view.game, view.session));

    auto* row = new QHBoxLayout;
    row->setSpacing(23);
    auto* panel = makePanel();
    auto* layout = panelLayout(panel, 8);
    auto* top = new QHBoxLayout;
    top->setSpacing(8);
    top->addWidget(makeLabel(tr("Synchronized tracks"), "h2"));
    top->addStretch();
    const auto tool = [this, top](const QString& text, const QString& name, auto action) {
        auto* button = makeButton(text, "ghost");
        button->setAccessibleName(name);
        button->setToolTip(name);
        connect(button, &QPushButton::clicked, this, action);
        top->addWidget(button);
    };
    const auto stall = [this](int direction) {
        if (!view_ || view_->spikes.empty()) return;
        const double at = view_->selectedSeconds.value_or(view_->fromSeconds);
        std::optional<double> next;
        for (const auto& s : view_->spikes) {
            if (direction > 0 && s.seconds > at + 0.001 && (!next || s.seconds < *next)) next = s.seconds;
            if (direction < 0 && s.seconds < at - 0.001 && (!next || s.seconds > *next)) next = s.seconds;
        }
        if (!next) return;
        request_.centerSeconds = next;
        request_.selectedSeconds = next;
        keepFocus_ = true;
        load();
    };
    const auto zoom = [this](double factor) {
        if (!view_) return;
        request_.spanSeconds = std::clamp(request_.spanSeconds * factor, 0.5, 60.0);
        request_.centerSeconds = view_->selectedSeconds.value_or((view_->fromSeconds + view_->toSeconds) / 2);
        keepFocus_ = true;
        load();
    };
    const auto move = [this](double fraction) {
        if (!view_) return;
        const double center = (view_->fromSeconds + view_->toSeconds) / 2 + fraction * (view_->toSeconds - view_->fromSeconds);
        request_.centerSeconds = std::clamp(center, 0.0, view_->seconds);
        request_.selectedSeconds.reset();
        keepFocus_ = true;
        load();
    };
    if (!view.spikes.empty()) {
        tool(tr("\u25C2 Stall"), tr("Previous stall"), [stall] { stall(-1); });
        tool(tr("Stall \u25B8"), tr("Next stall"), [stall] { stall(1); });
    }
    tool(QStringLiteral("\u2212"), tr("Show more time"), [zoom] { zoom(2.0); });
    tool(QStringLiteral("+"), tr("Show less time"), [zoom] { zoom(0.5); });
    top->addWidget(makeTag(tr("%1 s window").arg(view.toSeconds - view.fromSeconds, 0, 'g', 3)));
    layout->addLayout(top);
    auto* chart = new TrackChart(view);
    connect(chart, &TrackChart::picked, this, [this](double seconds) {
        request_.selectedSeconds = seconds;
        request_.centerSeconds = view_ ? std::optional<double>((view_->fromSeconds + view_->toSeconds) / 2) : std::nullopt;
        keepFocus_ = true;
        load();
    });
    connect(chart, &TrackChart::zoomed, this, zoom);
    connect(chart, &TrackChart::moved, this, move);
    connect(chart, &TrackChart::stallRequested, this, stall);
    layout->addWidget(chart, 1);
    layout->addWidget(makeRule());
    auto* foot = new QHBoxLayout;
    foot->addWidget(makeLabel(qs(application::clock(view.fromSeconds)) + " \xE2\x80\x94 " + qs(application::clock(view.toSeconds)), "note"));
    foot->addStretch();
    if (view.selectedSeconds)
        foot->addWidget(makeTag(tr("Selected \xC2\xB7 %1").arg(qs(application::clock(*view.selectedSeconds))), "warn"));
    layout->addLayout(foot);
    row->addWidget(panel, 70);

    auto* side = makePanel();
    auto* column = panelLayout(side, 9);
    column->addWidget(makeLabel(tr("SELECTED FRAME"), "eyebrow"));
    auto* value = new QHBoxLayout;
    value->setSpacing(6);
    value->addWidget(coloured(makeLabel(dashed(view.selectedMs)), theme::kOrange, 40, QFont::DemiBold), 0, Qt::AlignBottom);
    auto* unit = makeLabel(tr("ms"), "secondary");
    unit->setContentsMargins(0, 0, 0, 8);
    value->addWidget(unit, 0, Qt::AlignBottom);
    value->addStretch();
    column->addLayout(value);
    column->addWidget(makeLabel(qs(view.overText), "secondary"));
    column->addWidget(makeRule());
    column->addWidget(makeLabel(tr("What coincided?"), "h3"));
    column->addWidget(makeLabel(qs(view.coincided), "secondary", true));
    column->addWidget(makeRule());
    column->addWidget(makeLabel(tr("Possible cause"), "h3"));
    column->addWidget(makeLabel(qs(view.cause), "secondary", true));
    if (!view.causeTag.empty()) column->addWidget(makeTag(qs(view.causeTag), "warn"));
    column->addWidget(makeRule());
    column->addWidget(link(tr("Review game profile"), to(Screen::Profile, view.game)));
    column->addStretch();
    side->setFixedWidth(330);
    row->addWidget(side);
    body()->addLayout(row, 1);
    if (keepFocus_) chart->setFocus();
}

// ---- findings ----

FindingsPage::FindingsPage(AppController& controller, QWidget* parent)
    : Page(tr("Findings and retest"), parent), controller_(controller) {}

void FindingsPage::open(const std::optional<SessionId>& session) {
    const quint64 ticket = begin(session ? tr("Reading the findings\xE2\x80\xA6") : QString());
    if (!session) {
        showEmpty(tr("No session chosen"), tr("Open a recording from session history."), tr("Go to Sessions"), to(Screen::Sessions));
        return;
    }
    AppController* c = &controller_;
    controller_.load(Lane::Screens,
                    [c, id = *session](storage::Store& reader) {
                        (void)analysis::ensureAnalyzed(c->store(), id, &reader);
                        return loadedFrom(application::loadFindings(reader, id));
                    },
                    [this, ticket](Loaded<application::FindingsView> loaded) {
                        if (!current(ticket)) return;
                        setStatus(loaded.error);
                        if (loaded.view) show(*loaded.view);
                        emit this->loaded();
                    });
}

void FindingsPage::show(const application::FindingsView& view) {
    setSubtitle(qs(view.subtitle));
    addAction(tr("Compare hardware"), "", "compare", to(Screen::Compare, view.game));
    Destination retest = to(Screen::Capture, view.game);
    retest.conditions = view.conditions;
    addAction(tr("Plan a retest"), "primary", "ring", retest);

    auto* row = new QHBoxLayout;
    row->setSpacing(23);
    auto* left = makePanel();
    auto* list = panelLayout(left, 10);
    list->addWidget(makeLabel(tr("What affected gameplay?"), "h2"));
    list->addSpacing(6);
    if (view.findings.empty()) {
        list->addWidget(makeRule());
        list->addWidget(makeLabel(tr("None of the checks that could run found a sustained limit."), "secondary", true));
    }
    for (const auto& finding : view.findings) {
        list->addWidget(makeRule());
        auto* top = new QHBoxLayout;
        top->addWidget(makeLabel(qs(finding.title), "h3", true), 1);
        const bool unresolved = finding.badge == application::Badge::Unresolved;
        top->addWidget(makeTag(tr(application::badgeText(finding.badge)),
                               unresolved ? "warn" : finding.badge == application::Badge::Clear ? "" : "good"));
        list->addLayout(top);
        auto* text = makeLabel(qs(finding.text), "secondary", true);
        QStringList more;
        for (const auto& a : finding.alternatives) more << QStringLiteral("\u2022 ") + qs(a);
        for (const auto& l : finding.limitations) more << QStringLiteral("\u2022 ") + qs(l);
        if (!more.isEmpty()) text->setToolTip(tr("Also possible, and limits of this check:\n%1").arg(more.join('\n')));
        list->addWidget(text);
        if (!finding.ruleId.empty() && finding.badge != application::Badge::Clear) {
            Destination moments = to(Screen::Report, view.game, view.session);
            moments.rule = finding.ruleId;
            list->addWidget(link(tr("Show in system flow"), moments));
        }
    }
    if (!view.alsoClear.empty() || !view.notChecked.empty()) {
        list->addWidget(makeRule());
        QStringList clear;
        for (const auto& name : view.alsoClear) {
            // Mid-sentence: lower-case the first letter unless the name starts with an abbreviation.
            QString words = qs(name);
            if (words.size() > 1 && !words[1].isUpper()) words[0] = words[0].toLower();
            clear << words;
        }
        if (!clear.isEmpty()) list->addWidget(makeLabel(tr("No sign of: %1.").arg(clear.join(", ")), "note", true));
        for (const auto& [name, reason] : view.notChecked)
            list->addWidget(makeLabel(tr("Not checked \xC2\xB7 %1: %2").arg(qs(name), qs(reason)), "note", true));
    }
    if (view.traceSeconds) {
        Destination d = to(Screen::Trace, view.game, view.session);
        d.seconds = view.traceSeconds;
        list->addWidget(link(tr("Open trace evidence"), d));
    }
    list->addStretch();
    row->addWidget(left, 55);

    auto* right = makePanel();
    auto* next = panelLayout(right, 10);
    next->addWidget(makeLabel(tr("NEXT TEST / CHANGE ONE VARIABLE"), "eyebrow"));
    if (view.next) {
        next->addWidget(makeLabel(qs(view.next->title), "title", true));
        next->addWidget(makeLabel(qs(view.next->text), "secondary", true));
        next->addSpacing(8);
        for (const auto& [name, value] : view.next->settings) {
            auto* line = new QHBoxLayout;
            line->addWidget(makeLabel(qs(name), "secondary"));
            line->addStretch();
            line->addWidget(makeLabel(qs(value)));
            next->addLayout(line);
            next->addWidget(makeRule());
        }
        auto* what = new QFrame;
        what->setStyleSheet("QFrame{background:#1d251b;border:1px solid #38452c;border-radius:8px;} QLabel{border:none;background:transparent;}");
        auto* box = new QVBoxLayout(what);
        box->setContentsMargins(23, 18, 23, 18);
        box->addWidget(makeLabel(tr("What to compare"), "h3"));
        box->addWidget(makeLabel(tr("Check the new average and 1% low. If a stall remains, inspect that moment separately."),
                                 "secondary", true));
        next->addWidget(what);
    } else {
        next->addWidget(makeLabel(tr("No change suggested"), "title", true));
        next->addWidget(makeLabel(tr("Nothing here points to one setting. Recording the same route again shows how much results "
                                     "vary on their own."), "secondary", true));
    }
    next->addWidget(makeLabel(tr("Change settings in the game. Ludoris never writes them."), "note", true));
    next->addStretch();
    row->addWidget(right, 45);
    body()->addLayout(row);
    body()->addStretch();
}

// ---- retest ----

RetestPage::RetestPage(AppController& controller, QWidget* parent)
    : Page(tr("Did the change help?"), parent), controller_(controller) {}

void RetestPage::open(const std::optional<SessionId>& baseline, const std::optional<SessionId>& candidate) {
    const quint64 ticket = begin(baseline && candidate ? tr("Comparing the two runs\xE2\x80\xA6") : QString());
    if (!baseline || !candidate) {
        showEmpty(tr("No retest yet"), tr("Record the same route again with one setting changed, then compare the two."),
                  tr("Go to Sessions"), to(Screen::Sessions));
        return;
    }
    AppController* c = &controller_;
    controller_.run([c, a = *baseline, b = *candidate] { return loadedFrom(application::loadRetest(c->store(), a, b)); },
                    [this, ticket](Loaded<application::RetestView> loaded) {
                        if (!current(ticket)) return;
                        setStatus(loaded.error);
                        if (loaded.view) show(*loaded.view);
                        emit this->loaded();
                    });
}

void RetestPage::show(const application::RetestView& view) {
    setSubtitle(qs(view.subtitle));
    addAction(tr("All sessions"), "", "clock", to(Screen::Sessions, view.game));
    addAction(view.hitches ? tr("Inspect stall") : tr("Inspect timeline"), "primary", "trace",
              to(Screen::Trace, view.game, view.candidate));

    auto* what = makePanel();
    auto* layout = panelLayout(what, 12);
    auto* top = new QHBoxLayout;
    top->setSpacing(14);
    top->addWidget(makeTag(tr("Baseline")));
    top->addWidget(makeLabel(qs(view.baselineTitle), "h3"));
    top->addWidget(makeIcon("forward", theme::kText, 17));
    top->addWidget(makeTag(tr("Retest"), "good"));
    top->addWidget(makeLabel(qs(view.candidateTitle), "h3"));
    top->addStretch();
    top->addWidget(makeTag(qs(view.tag), view.tag == "One setting changed" ? "good" : "warn"));
    layout->addLayout(top);
    layout->addWidget(makeLabel(qs(view.sameText), "secondary", true));
    if (!view.settingChanges.empty()) {
        layout->addWidget(makeRule());
        layout->addWidget(makeLabel(tr("Settings that differ"), "h3"));
        for (const auto& change : view.settingChanges) layout->addWidget(makeLabel(qs(change), "secondary", true));
    }
    body()->addWidget(what);

    auto* cards = new QHBoxLayout;
    cards->setSpacing(23);
    for (const auto& metric : view.metrics) {
        auto* panel = makePanel();
        auto* card = panelLayout(panel, 10);
        auto* head = new QHBoxLayout;
        head->addWidget(makeLabel(qs(metric.title), "h2"));
        head->addStretch();
        if (metric.percent)
            head->addWidget(makeTag(QStringLiteral("%1%2%").arg(*metric.percent >= 0 ? "+" : "\u2212")
                                        .arg(std::fabs(*metric.percent), 0, 'f', std::fabs(*metric.percent) < 10 ? 1 : 0),
                                    *metric.percent >= 0 ? "good" : "warn"));
        card->addLayout(head);
        card->addSpacing(16);
        const double scale = std::max(metric.baseline.value_or(0), metric.candidate.value_or(0)) * 1.1;
        const auto bar = [&](const std::string& name, const std::optional<double>& value, const QColor& color) {
            auto* line = new QHBoxLayout;
            line->addWidget(makeLabel(qs(name), "secondary"));
            line->addStretch();
            line->addWidget(makeLabel(value ? tr("%1 FPS").arg(dashed(value)) : dashed(value), "h3"));
            card->addLayout(line);
            auto* range = new RangeBar(0, scale > 0 ? scale : 1);
            if (value) range->setValue(*value, color);
            card->addWidget(range);
        };
        bar(view.baselineTitle, metric.baseline, QColor(0x8a, 0x95, 0x9d));
        bar(view.candidateTitle, metric.candidate, theme::kLime);
        card->addSpacing(8);
        card->addWidget(makeRule());
        card->addSpacing(6);
        card->addWidget(makeLabel(qs(metric.text), "secondary", true));
        cards->addWidget(panel, 1);
    }
    body()->addLayout(cards);

    auto* verdict = makePanel();
    auto* line = new QHBoxLayout(verdict);
    line->setContentsMargins(29, 22, 29, 22);
    auto* words = new QVBoxLayout;
    words->setSpacing(8);
    words->addWidget(makeLabel(qs(view.headline), "h2", true));
    words->addWidget(makeLabel(qs(view.text), "secondary", true));
    line->addLayout(words, 1);
    line->addWidget(link(tr("View findings"), to(Screen::Findings, view.game, view.candidate)), 0, Qt::AlignVCenter);
    body()->addWidget(verdict);
    for (const auto& caveat : view.caveats) body()->addWidget(makeLabel(qs(caveat), "note", true));
    body()->addStretch();
}

}  // namespace ludoris::desktop
