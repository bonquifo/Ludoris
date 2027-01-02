#include "overview_page.h"

#include "flow_view.h"

#include "analysis/game/game_analysis.h"
#include "application/experiments.h"
#include "application/format.h"
#include "charts.h"
#include "theme.h"
#include "widgets.h"

#include <QComboBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QVBoxLayout>

#include <map>

namespace ludoris::desktop {

namespace {

using application::number;
namespace game_analysis = analysis::game;

constexpr int kCurrent = -1;
constexpr int kAll = -2;

QVBoxLayout* panelLayout(QFrame* panel, int spacing = 8) {
    auto* layout = new QVBoxLayout(panel);
    layout->setContentsMargins(24, 20, 24, 20);
    layout->setSpacing(spacing);
    return layout;
}

QString duration(double seconds) {
    return qs(application::duration(static_cast<std::int64_t>(seconds * 1e9)));
}

QString statusWord(game_analysis::RuleStatus status) {
    using S = game_analysis::RuleStatus;
    switch (status) {
        case S::Recurring: return OverviewPage::tr("Recurring");
        case S::Occasional: return OverviewPage::tr("Occasional");
        case S::SeenOnce: return OverviewPage::tr("Seen once");
        case S::GoneAfterChange: return OverviewPage::tr("Gone after a change");
        case S::NotSeen: return OverviewPage::tr("Not seen");
        case S::CannotCheck: break;
    }
    return OverviewPage::tr("Could not be checked");
}

QString tone(game_analysis::RuleStatus status) {
    using S = game_analysis::RuleStatus;
    return status == S::Recurring ? QStringLiteral("warn") : status == S::GoneAfterChange ? QStringLiteral("good") : QString();
}

// A column of items under a heading, with a mark before each.
QFrame* itemPanel(const QString& heading, const QString& mark, const QColor& color, const std::vector<game_analysis::Item>& items,
                  const QString& none) {
    auto* panel = makePanel();
    auto* layout = panelLayout(panel);
    layout->addWidget(makeLabel(heading, "h2"));
    if (items.empty()) layout->addWidget(makeLabel(none, "secondary", true));
    for (const auto& item : items) {
        auto* row = new QHBoxLayout;
        row->setSpacing(10);
        auto* sign = makeLabel(mark);
        sign->setStyleSheet(QStringLiteral("color:%1;").arg(color.name()));
        row->addWidget(sign, 0, Qt::AlignTop);
        row->addWidget(makeLabel(qs(item.text), "secondary", true), 1);
        layout->addLayout(row);
    }
    layout->addStretch();
    return panel;
}

// Stalls take a small part of the time, so two decimals, and "<0.01" for what would otherwise read as none.
QString stallText(const std::optional<double>& share) {
    if (share && *share > 0 && *share < 0.0001) return QStringLiteral("<0.01");
    return qs(number(share ? std::optional<double>(*share * 100) : std::nullopt, 2));
}

QWidget* tile(const QString& title, const QString& value, const QString& unit) {
    auto* box = new QWidget;
    box->setObjectName("bare");
    box->setAccessibleName(title + " " + value + " " + unit);
    auto* layout = new QVBoxLayout(box);
    layout->setContentsMargins(20, 16, 16, 16);
    layout->setSpacing(6);
    layout->addWidget(makeLabel(title, "secondary"));
    auto* figure = new QHBoxLayout;
    figure->setSpacing(6);
    auto* big = makeLabel(value);
    big->setStyleSheet(QStringLiteral("font-size:28px;font-weight:600;"));
    figure->addWidget(big, 0, Qt::AlignBottom);
    figure->addWidget(makeLabel(unit, "secondary"), 0, Qt::AlignBottom);
    figure->addStretch();
    layout->addLayout(figure);
    return box;
}

// GAME_SUMMARY_PLAN §1: the same sections for every game, each saying so when it has nothing.
QFrame* summaryPanel(const game_analysis::GameSummary& s) {
    auto* panel = makePanel();
    auto* layout = panelLayout(panel, 8);
    layout->addWidget(makeLabel(qs(s.headline), "title", true));
    if (!s.splitLine.empty()) layout->addWidget(makeLabel(qs(s.splitLine), "secondary", true));
    for (const auto& sentence : s.explanation) layout->addWidget(makeLabel(qs(sentence), {}, true));

    auto* grid = new QGridLayout;
    grid->setContentsMargins(0, 8, 0, 0);
    grid->setHorizontalSpacing(24);
    grid->setVerticalSpacing(12);
    grid->setColumnStretch(1, 1);
    int row = 0;
    const auto section = [&](const QString& title, const std::vector<std::string>& lines, const QString& none) {
        auto* name = makeLabel(title, "eyebrow");
        grid->addWidget(name, row, 0, Qt::AlignTop);
        auto* text = new QVBoxLayout;
        text->setSpacing(3);
        QStringList spoken;
        if (lines.empty()) text->addWidget(makeLabel(none, "secondary", true));
        for (const auto& line : lines) {
            text->addWidget(makeLabel(qs(line), "secondary", true));
            spoken << qs(line);
        }
        name->setAccessibleDescription(spoken.join(". "));
        grid->addLayout(text, row++, 1);
    };
    const QString notMeasured = OverviewPage::tr("Not measured");
    section(OverviewPage::tr("HOW IT RUNS"), s.howItRuns, notMeasured);
    section(OverviewPage::tr("WHAT THIS PC CAN DO"), s.canDo, notMeasured);
    section(OverviewPage::tr("WHAT IT USES"), s.uses, notMeasured);
    section(OverviewPage::tr("TEMPERATURE & POWER"), s.temperature, notMeasured);
    section(OverviewPage::tr("YOUR HARDWARE"), s.yourHardware, OverviewPage::tr("Could not be checked"));
    section(OverviewPage::tr("WHAT HOLDS IT BACK"), s.holdsBack, OverviewPage::tr("Nothing found that costs performance"));
    section(OverviewPage::tr("WHAT WORKS WELL"), s.worksWell, OverviewPage::tr("Nothing stands out yet"));
    section(OverviewPage::tr("WORTH TRYING"), s.worthTrying, OverviewPage::tr("Nothing to change"));
    section(OverviewPage::tr("HOW SURE"), s.howSure, notMeasured);
    layout->addLayout(grid);
    return panel;
}

Destination sessionDestination(Screen screen, const GameId& game, const SessionId& session) {
    Destination d;
    d.screen = screen;
    d.game = game;
    d.session = session;
    return d;
}

}  // namespace

OverviewPage::OverviewPage(AppController& controller, QWidget* parent) : Page(tr("Overview"), parent), controller_(controller) {}

void OverviewPage::open(const GameId& game) {
    const bool same = game_ && *game_ == game;
    if (!same) {
        choice_ = {};
        stamp_.clear();
        loading_ = false;
    }
    game_ = game;
    // Kept as it is while nothing it shows has changed: rebuilding it reads the recordings again.
    if (same && loading_) return;
    if (same && !stamp_.empty()) {
        const auto now = application::gameStamp(controller_.store(), game, application::systemNow());
        if (now && now.value() == stamp_) return;
    }
    load();
}

void OverviewPage::load() {
    const quint64 ticket = begin(tr("Reading the game\xE2\x80\x99s recordings\xE2\x80\xA6"));
    loading_ = true;
    stamp_.clear();
    AppController* c = &controller_;
    controller_.load(
        Lane::Screens,
        [c, id = *game_, choice = choice_](storage::Store& reader) {
            application::analyzePending(c->store(), reader, id);
            // Taken before reading, so that a change made while reading shows on the next visit.
            const auto stamp = application::gameStamp(reader, id, application::systemNow());
            Data result{application::loadGameAnalysis(reader, id, application::systemNow(), choice),
                        application::engineSection(reader, id),
                        {},
                        stamp ? stamp.value() : std::string()};
            if (result.analysis && result.analysis.value().recordings.empty())
                if (auto files = application::loadGameProfile(c->store(), id, application::systemNow()))
                    result.files = std::move(files.value());
            return result;
        },
        [this, ticket](Data result) {
            if (!current(ticket)) return;
            loading_ = false;
            if (result.analysis) stamp_ = result.stamp;
            setStatus({});
            if (!result.analysis) setStatus(qs(result.analysis.error().userMessage));
            else show(result);
            emit loaded();
        });
}

void OverviewPage::showWithoutRecordings(const Data& found) {
    auto* panel = makePanel();
    auto* layout = panelLayout(panel, 10);
    layout->addWidget(makeLabel(tr("Record a session to see how this game runs"), "title", true));
    layout->addWidget(makeLabel(tr("Play as you normally would while Ludoris records. Every recording adds to what this page says."),
                                "secondary", true));
    auto* actions = new QHBoxLayout;
    Destination capture;
    capture.screen = Screen::Capture;
    capture.game = *game_;
    auto* record = makeButton(tr("Set up a recording"), "primary");
    connect(record, &QPushButton::clicked, this, [this, capture] { emit navigate(capture); });
    actions->addWidget(record);
    Destination estimate;
    estimate.screen = Screen::Estimate;
    estimate.game = *game_;
    actions->addWidget(link(tr("See what it may run like"), estimate));
    actions->addStretch();
    layout->addLayout(actions);
    body()->addWidget(panel);

    if (!found.files) return;
    auto* facts = makePanel();
    auto* list = panelLayout(facts);
    list->addWidget(makeLabel(tr("What the files show"), "h2"));
    if (!found.files->inspected)
        list->addWidget(makeLabel(tr("The files have not been inspected yet (Files and code tab)."), "secondary", true));
    for (const auto& row : found.files->rows)
        list->addWidget(makeLabel(qs(row.title + ": " + row.detail), "secondary", true));
    body()->addWidget(facts);
}

void OverviewPage::show(const Data& found) {
    const auto& view = found.analysis.value();
    const auto& result = view.result;
    if (view.recordings.empty()) {
        showWithoutRecordings(found);
        body()->addStretch();
        return;
    }
    // Recordings that do not count yet (too short, left out, from another PC) are still listed below.
    if (result.setups.empty()) {
        auto* panel = makePanel();
        auto* layout = panelLayout(panel);
        layout->addWidget(makeLabel(tr("No recording counts towards an answer yet"), "title", true));
        std::map<std::string, int> reasons;
        for (const auto& l : result.leftOut) ++reasons[l.reason];
        for (const auto& [reason, count] : reasons)
            layout->addWidget(makeLabel(tr("%n recording(s): ", nullptr, count) + qs(reason), "secondary", true));
        if (!result.otherPcs.empty())
            layout->addWidget(makeLabel(tr("%n recording(s) came from another PC.", nullptr,
                                           static_cast<int>(result.otherPcs.size())),
                                        "secondary", true));
        layout->addWidget(makeLabel(tr("Record a longer session of normal play."), "secondary", true));
        body()->addWidget(panel);
        addRecent(view);
        body()->addStretch();
        return;
    }

    // ---- which recordings ----
    auto* top = new QHBoxLayout;
    top->setSpacing(10);
    top->addWidget(makeLabel(result.shown ? tr("SETUP") : tr("ALL SETUPS"), "eyebrow"));
    auto* picker = new QComboBox;
    picker->setAccessibleName(tr("Setup shown"));
    for (std::size_t i = 0; i < result.setups.size(); ++i) {
        const QString name = i < view.setupNames.size() ? qs(view.setupNames[i]) : QString();
        const bool current = static_cast<int>(i) == result.currentSetup;
        picker->addItem(current ? tr("Current setup: %1").arg(name) : name, static_cast<int>(current ? kCurrent : i));
    }
    if (result.setups.size() > 1) picker->addItem(tr("All setups together"), kAll);
    const int chosen = choice_.kind == game_analysis::SetupChoice::Kind::All ? kAll
                       : choice_.kind == game_analysis::SetupChoice::Kind::Index ? choice_.index : kCurrent;
    if (const int at = picker->findData(chosen); at >= 0) picker->setCurrentIndex(at);
    connect(picker, &QComboBox::activated, this, [this, picker](int index) {
        const int value = picker->itemData(index).toInt();
        choice_ = value == kCurrent ? game_analysis::SetupChoice{}
                  : value == kAll ? game_analysis::SetupChoice{game_analysis::SetupChoice::Kind::All, 0}
                                  : game_analysis::SetupChoice{game_analysis::SetupChoice::Kind::Index, value};
        load();
    });
    top->addWidget(picker);
    top->addWidget(makeLabel(tr("%n recording(s)", nullptr, result.numbers.recordings) + QStringLiteral(" \u00B7 ") +
                                 duration(result.numbers.seconds),
                             "secondary"));
    top->addStretch();
    body()->addLayout(top);

    // ---- summary, or the verdict where there is not enough for one ----
    const bool summarised = result.summary.available;
    auto* verdict = summarised ? summaryPanel(result.summary) : makePanel();
    auto* words = summarised ? static_cast<QVBoxLayout*>(verdict->layout()) : panelLayout(verdict);
    if (!summarised) words->addWidget(makeLabel(tr("Verdict"), "h2"));
    if (result.numbers.recordings == 1) words->addWidget(makeTag(tr("Based on one recording"), "warn"), 0, Qt::AlignLeft);
    if (!summarised) {
        if (result.verdict.empty()) words->addWidget(makeLabel(tr("These recordings hold too little to say more yet."), "secondary", true));
        for (const auto& sentence : result.verdict) words->addWidget(makeLabel(qs(sentence), {}, true));
    }
    if (const auto* experiment = application::experimentTemplate(result.openQuestion)) {
        Destination how;
        how.screen = Screen::Game;
        how.game = *game_;
        how.tab = GameTab::HowItWorks;
        words->addWidget(link(tr("Find out: %1").arg(qs(experiment->question)), how));
    }
    body()->addWidget(verdict);

    // ---- numbers ----
    const auto& n = result.numbers;
    auto* tiles = makePanel();
    auto* row = new QHBoxLayout(tiles);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(0);
    row->addWidget(tile(tr("Average"), qs(number(n.avgFps)), tr("FPS")), 1);
    row->addWidget(tile(tr("1% low"), qs(number(n.onePercentLowFps)), tr("FPS")), 1);
    if (n.shownFps) row->addWidget(tile(tr("Shown on screen"), qs(number(n.shownFps)), tr("FPS")), 1);
    row->addWidget(tile(tr("Stutters"), qs(number(n.stuttersPerHour, 0)), tr("an hour")), 1);
    row->addWidget(tile(tr("Stall rate"), stallText(n.stallShare), tr("% of the time")), 1);
    if (n.recordings > 1 && n.lowestAvgFps && n.highestAvgFps)
        row->addWidget(tile(tr("Average, per recording"), tr("%1\u2013%2").arg(qs(number(n.lowestAvgFps, 0)), qs(number(n.highestAvgFps, 0))),
                            tr("FPS")),
                       1);
    body()->addWidget(tiles);

    // ---- trend ----
    TrendChart* trend = nullptr;
    if (result.trend.size() > 1) {
        std::vector<TrendChart::Point> points;
        for (const auto& t : result.trend) {
            const auto* r = view.find(t.sessionId);
            TrendChart::Point point;
            point.avgFps = t.avgFps;
            point.lowFps = t.onePercentLowFps;
            point.changed = !t.changed.empty();
            point.detail = (r ? qs(r->when) + QStringLiteral(" \u00B7 ") + qs(r->title) : QString()) + QStringLiteral(": ") +
                           tr("%1 average, %2 1% low").arg(qs(number(t.avgFps)), qs(number(t.onePercentLowFps)));
            if (point.changed) {
                QStringList names;
                for (const auto& field : t.changed) names << qs(game_analysis::fieldTitle(field));
                point.detail += tr(" (changed: %1)").arg(names.join(", "));
            }
            points.push_back(std::move(point));
        }
        auto* panel = makePanel();
        auto* layout = panelLayout(panel);
        layout->addWidget(makeLabel(tr("Recording by recording"), "h2"));
        trend = new TrendChart(std::move(points));
        layout->addWidget(trend);
        body()->addWidget(panel);
    }

    // ---- strengths and weaknesses (the summary says both when there is one) ----
    if (!summarised) {
        auto* sides = new QHBoxLayout;
        sides->setSpacing(18);
        sides->addWidget(itemPanel(tr("Strengths"), QStringLiteral("\u2713"), theme::kLime, result.strengths,
                                   result.strengthsNote.empty() ? tr("None named yet.") : qs(result.strengthsNote)),
                         1);
        sides->addWidget(itemPanel(tr("Weaknesses"), QStringLiteral("\u25B2"), theme::kOrange, result.weaknesses,
                                   tr("No recurring problem was found.")),
                         1);
        body()->addLayout(sides);
    }

    // ---- system flow ----
    auto* flow = new FlowPanel(controller_);
    std::vector<std::pair<QString, SessionId>> sources;
    for (auto t = result.trend.rbegin(); t != result.trend.rend(); ++t)
        if (const auto* r = view.find(t->sessionId))
            sources.emplace_back(qs(r->when) + QStringLiteral(" \u00B7 ") + qs(r->length) + QStringLiteral(" \u00B7 ") + qs(r->title),
                                 r->id);
    flow->setSources(sources);
    connect(flow, &FlowPanel::navigate, this, &OverviewPage::navigate);
    if (trend) {   // a point of the trend shows that recording's flow
        std::vector<SessionId> order;
        for (const auto& t : result.trend)
            if (const auto* r = view.find(t.sessionId)) order.push_back(r->id);
        connect(trend, &TrendChart::picked, flow, [flow, order](int index) {
            if (index >= 0 && index < static_cast<int>(order.size())) flow->selectSource(order[static_cast<std::size_t>(index)]);
        });
    }
    auto* flowPanel = makePanel();
    panelLayout(flowPanel)->addWidget(flow);
    body()->addWidget(flowPanel);
    flow->showGame(*game_, choice_);

    // ---- findings across recordings ----
    int unchecked = 0;
    std::vector<const game_analysis::RuleRow*> shown;
    for (const auto& rule : result.rules) {
        if (rule.status == game_analysis::RuleStatus::CannotCheck) ++unchecked;
        else if (rule.status != game_analysis::RuleStatus::NotSeen) shown.push_back(&rule);
    }
    if (!shown.empty() || unchecked > 0) {
        auto* panel = makePanel();
        auto* layout = panelLayout(panel);
        layout->addWidget(makeLabel(tr("Findings across recordings"), "h2"));
        for (const auto* rule : shown) {
            auto* line = new QHBoxLayout;
            line->setSpacing(14);
            line->addWidget(makeLabel(qs(rule->title), "h3", true), 1);
            line->addWidget(makeTag(statusWord(rule->status), tone(rule->status)), 0, Qt::AlignVCenter);
            line->addWidget(makeLabel(tr("%1 of %2").arg(rule->triggered).arg(rule->total), "secondary"));
            if (const auto* r = view.find(rule->clearestSession)) {
                auto* open = link(tr("Clearest one"), sessionDestination(Screen::Findings, *game_, r->id));
                open->setAccessibleName(tr("%1: open the recording that shows it most").arg(qs(rule->title)));
                line->addWidget(open);
            }
            layout->addLayout(line);
        }
        if (shown.empty()) layout->addWidget(makeLabel(tr("No check found a problem."), "secondary"));
        if (unchecked > 0)
            layout->addWidget(makeLabel(tr("%n check(s) could not run on any of these recordings.", nullptr, unchecked), "note", true));
        body()->addWidget(panel);
    }

    // ---- engine, patterns, what changed ----
    const auto plainPanel = [this](const QString& heading, const std::vector<std::string>& lines) {
        if (lines.empty()) return;
        auto* panel = makePanel();
        auto* layout = panelLayout(panel);
        layout->addWidget(makeLabel(heading, "h2"));
        for (const auto& line : lines) layout->addWidget(makeLabel(qs(line), "secondary", true));
        body()->addWidget(panel);
    };
    if (found.engine) {
        std::vector<std::string> lines;
        for (const auto& line : found.engine.value().lines)
            lines.push_back(line.observed ? line.text : line.text + " (likely)");
        plainPanel(found.engine.value().engine == "unity"    ? tr("Unity")
                   : found.engine.value().engine == "unreal" ? tr("Unreal Engine")
                                                            : tr("Engine"),
                   lines);
    }
    plainPanel(tr("When stutters happen"), result.patterns);
    plainPanel(tr("What changed"), result.whatChanged);

    addRecent(view);
    if (!result.method.empty()) body()->addWidget(makeLabel(qs(result.method), "note", true));
    body()->addStretch();
}

void OverviewPage::addRecent(const application::GameAnalysisView& view) {
    auto* recent = makePanel();
    auto* list = panelLayout(recent);
    list->addWidget(makeLabel(tr("Recent recordings"), "h2"));
    int listed = 0;
    for (const auto& r : view.recordings) {
        if (listed++ == 5) break;
        auto* line = new QHBoxLayout;
        line->setSpacing(14);
        line->addWidget(makeLabel(qs(r.when), "h3"));
        line->addWidget(makeLabel(qs(r.title + application::kDot + r.length), "secondary", true), 1);
        if (r.leftOut) line->addWidget(makeTag(tr("Left out of the analysis")));
        if (r.imported) line->addWidget(makeTag(tr("Another PC")));
        auto* open = link(tr("Report"), sessionDestination(Screen::Report, *game_, r.id));
        open->setAccessibleName(tr("Report of %1 %2").arg(qs(r.when), qs(r.title)));
        line->addWidget(open);
        list->addLayout(line);
    }
    Destination all;
    all.screen = Screen::Sessions;
    all.game = *game_;
    list->addWidget(link(tr("All sessions"), all));
    body()->addWidget(recent);
}

}  // namespace ludoris::desktop
