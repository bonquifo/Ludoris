#include "estimate_pages.h"

#include "analysis/report/reference.h"
#include "application/format.h"
#include "charts.h"
#include "conditions_dialog.h"
#include "theme.h"
#include "widgets.h"

#include <QFileDialog>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace ludoris::desktop {

namespace {

using application::FigureKind;
using application::number;

struct EstimateLoad {
    TestConditions conditions;
    application::EstimateView view;
};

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

QColor colourOf(FigureKind kind) { return kind == FigureKind::Estimated ? theme::kBlue : theme::kLime; }

// A scale that holds every figure and the target, in round steps.
std::pair<double, double> scaleFor(double low, double high) {
    const double step = high - low > 100 ? 50 : 10;
    const double bottom = std::max(0.0, std::floor((low - step) / step) * step);
    const double top = std::ceil((high + step) / step) * step;
    return {bottom, top};
}

}  // namespace

EstimatePage::EstimatePage(AppController& controller, QWidget* parent)
    : Page(tr("Before you play"), parent), controller_(controller) {}

void EstimatePage::open(const std::optional<GameId>& game, const std::optional<TestConditions>& conditions) {
    game_ = game;
    conditions_ = conditions;
    load();
}

void EstimatePage::load() {
    const quint64 ticket = begin(game_ ? tr("Looking through this game\xE2\x80\x99s recordings\xE2\x80\xA6") : QString());
    if (!game_) {
        showEmpty(tr("No game chosen"), tr("Add a game or open one from your library first."), tr("Go to My games"), to(Screen::Library));
        return;
    }
    AppController* c = &controller_;
    controller_.run(
        [c, game = *game_, wanted = conditions_]() -> Loaded<EstimateLoad> {
            EstimateLoad out;
            if (wanted) {
                out.conditions = *wanted;
            } else {
                auto last = application::lastConditions(c->store(), game);
                if (!last) return {std::nullopt, qs(last.error().userMessage)};
                out.conditions = last.value();
            }
            auto view = application::loadEstimate(c->store(), game, out.conditions);
            if (!view) return {std::nullopt, qs(view.error().userMessage)};
            out.view = std::move(view.value());
            return {std::move(out), {}};
        },
        [this, ticket](Loaded<EstimateLoad> loaded) {
            if (!current(ticket)) return;
            setStatus(loaded.error);
            if (loaded.view) {
                conditions_ = loaded.view->conditions;
                show(loaded.view->view);
            }
            emit this->loaded();
        });
}

void EstimatePage::show(const application::EstimateView& view) {
    setSubtitle(qs(view.subtitle));
    Destination capture = to(Screen::Capture, view.game);
    capture.conditions = conditions_;
    addAction(tr("Set up capture"), "primary", "ring", capture);

    auto* headline = makePanel();
    auto* row = new QHBoxLayout(headline);
    row->setContentsMargins(33, 26, 33, 26);
    row->setSpacing(30);
    auto* left = new QVBoxLayout;
    left->setSpacing(10);
    auto* tags = new QHBoxLayout;
    tags->setSpacing(15);
    tags->addWidget(makeTag(view.figure.kind == FigureKind::Estimated  ? tr("Estimate")
                            : view.figure.kind == FigureKind::Measured ? tr("Measured")
                                                                       : tr("No figure")));
    tags->addWidget(makeLabel(qs(view.basis), "note"));
    tags->addStretch();
    left->addLayout(tags);
    if (view.figure.kind != FigureKind::None) {
        auto* value = new QHBoxLayout;
        value->setSpacing(14);
        auto* big = makeLabel(qs(view.figure.text));
        big->setStyleSheet("font-size:56px;font-weight:600;");
        value->addWidget(big, 0, Qt::AlignBottom);
        auto* unit = makeLabel(tr("FPS average"), "secondary");
        unit->setContentsMargins(0, 0, 0, 13);
        value->addWidget(unit, 0, Qt::AlignBottom);
        value->addStretch();
        left->addLayout(value);
        left->addWidget(makeLabel(qs(view.verdict), "secondary", true));
    } else {
        left->addWidget(makeLabel(tr("Record a baseline to see a figure"), "title", true));
        for (const auto& needed : view.needed) left->addWidget(makeLabel(qs(needed), "secondary", true));
    }
    left->addStretch();
    row->addLayout(left, 1);
    if (view.figure.kind != FigureKind::None) {
        auto* right = new QVBoxLayout;
        right->setSpacing(8);
        right->addStretch();
        right->addWidget(makeLabel(view.figure.kind == FigureKind::Estimated ? tr("EXPECTED RANGE") : tr("MEASURED RANGE"), "eyebrow"));
        const double low = *view.figure.low, high = *view.figure.high;
        const auto [bottom, top] = scaleFor(std::min(low, view.targetFps.value_or(low)), std::max(high, view.targetFps.value_or(high)));
        auto* bar = new RangeBar(bottom, top);
        bar->setRange(low, high, colourOf(view.figure.kind));
        bar->setTarget(view.targetFps, true);
        bar->setTicks(true);
        bar->setMinimumWidth(240);
        bar->setAccessibleName(tr("Range %1 FPS").arg(qs(view.figure.text)));
        right->addWidget(bar);
        right->addStretch();
        row->addLayout(right);
    }
    body()->addWidget(headline);

    auto* middle = new QHBoxLayout;
    middle->setSpacing(23);
    auto* conditions = makePanel();
    auto* list = panelLayout(conditions, 0);
    auto* top = new QHBoxLayout;
    top->addWidget(makeLabel(tr("Test conditions"), "h2"));
    top->addStretch();
    auto* edit = makeButton(tr("Change"), "link");
    edit->setAccessibleName(tr("Change test conditions"));
    connect(edit, &QPushButton::clicked, this, [this] {
        ConditionsDialog dialog(conditions_.value_or(TestConditions{}), this);
        if (dialog.exec() != QDialog::Accepted) return;
        conditions_ = dialog.conditions();
        load();
    });
    top->addWidget(edit);
    list->addLayout(top);
    list->addSpacing(8);
    bool first = true;
    for (const auto& [name, value] : view.conditionRows) {
        if (!first) list->addWidget(makeRule());
        first = false;
        auto* line = new QHBoxLayout;
        line->setContentsMargins(0, 11, 0, 11);
        line->addWidget(makeLabel(qs(name), "secondary"));
        line->addStretch();
        line->addWidget(makeLabel(qs(value)));
        list->addLayout(line);
    }
    list->addStretch();
    middle->addWidget(conditions, 1);

    auto* reliability = makePanel();
    auto* column = panelLayout(reliability, 10);
    column->addWidget(makeLabel(tr("How reliable is this?"), "h2"));
    column->addWidget(makeLabel(qs(view.reliability.empty() ? std::string("There is nothing to judge yet.") : view.reliability),
                                "secondary", true));
    column->addWidget(makeRule());
    column->addWidget(makeLabel(tr("Latest constraint seen"), "h3"));
    column->addWidget(makeLabel(qs(view.constraintTitle), "secondary", true));
    column->addWidget(makeLabel(qs(view.constraintText), "note", true));
    column->addWidget(makeRule());
    auto* foot = new QHBoxLayout;
    if (view.limitedEvidence) foot->addWidget(makeTag(tr("Limited evidence"), "warn"));
    foot->addStretch();
    foot->addWidget(link(tr("Compare GPUs"), to(Screen::Compare, view.game)));
    column->addLayout(foot);
    column->addStretch();
    middle->addWidget(reliability, 1);
    body()->addLayout(middle);
    body()->addStretch();
}

// ---- compare builds ----

ComparePage::ComparePage(AppController& controller, QWidget* parent) : Page(tr("Compare builds"), parent), controller_(controller) {}

void ComparePage::open(const std::optional<GameId>& game) {
    if (game != game_) extra_.clear();
    game_ = game;
    load();
}

void ComparePage::load() {
    const quint64 ticket = begin(game_ ? tr("Comparing recordings\xE2\x80\xA6") : QString());
    if (!game_) {
        showEmpty(tr("No game chosen"), tr("Add a game or open one from your library first."), tr("Go to My games"), to(Screen::Library));
        return;
    }
    AppController* c = &controller_;
    controller_.run([c, game = *game_, extra = extra_] { return loadedFrom(application::loadCompare(c->store(), game, extra)); },
                    [this, ticket](Loaded<application::CompareView> loaded) {
                        if (!current(ticket)) return;
                        setStatus(loaded.error);
                        if (loaded.view) show(*loaded.view);
                        emit this->loaded();
                    });
}

void ComparePage::show(const application::CompareView& view) {
    setSubtitle(qs(view.subtitle));
    if (!view.baseline) {
        showEmpty(tr("Nothing measured yet"), qs(view.missing), tr("Set up a capture"), to(Screen::Capture, view.game));
        return;
    }
    Destination baseline = to(Screen::Report, view.game);
    baseline.session = view.baseline;
    addAction(tr("View baseline"), "", "chart", baseline);

    auto* row = new QHBoxLayout;
    row->setSpacing(23);
    auto* panel = makePanel();
    auto* list = panelLayout(panel, 8);
    auto* top = new QHBoxLayout;
    top->addWidget(makeLabel(tr("Average frame rate"), "h2"));
    top->addStretch();
    if (view.targetFps) top->addWidget(makeTag(tr("%1 FPS target").arg(qs(number(*view.targetFps, 0))), "good"));
    list->addLayout(top);
    list->addSpacing(10);

    double highest = view.targetFps.value_or(0);
    for (const auto& r : view.rows) highest = std::max(highest, r.figure.high.value_or(0));
    const double scale = std::max(30.0, std::ceil(highest * 1.15 / 30) * 30);
    for (const auto& r : view.rows) {
        auto* line = new QHBoxLayout;
        line->addWidget(makeLabel(qs(r.name), "h3"));
        line->addStretch();
        auto* value = makeLabel(r.figure.kind == FigureKind::None ? tr("No match") : tr("%1 FPS").arg(qs(r.figure.text)), "h3");
        value->setStyleSheet(QStringLiteral("color:%1;").arg(
            r.figure.kind == FigureKind::None ? theme::kSecondary.name() : colourOf(r.figure.kind).name()));
        line->addWidget(value);
        list->addLayout(line);
        auto* bar = new RangeBar(0, scale);
        if (r.figure.kind == FigureKind::Estimated) bar->setRange(*r.figure.low, *r.figure.high, theme::kBlue);
        else if (r.figure.kind == FigureKind::Measured) bar->setValue(*r.figure.high, theme::kLime);
        bar->setTarget(view.targetFps, false);
        bar->setAccessibleName(r.figure.kind == FigureKind::None ? tr("%1: no match").arg(qs(r.name))
                                                                  : tr("%1: %2 FPS").arg(qs(r.name), qs(r.figure.text)));
        bar->setToolTip(qs(r.note));
        list->addWidget(bar);
        list->addSpacing(16);
    }
    auto* axis = new RangeBar(0, scale);
    axis->setTicks(true);
    list->addWidget(axis);
    list->addWidget(makeRule());
    auto* legend = new QHBoxLayout;
    legend->setSpacing(15);
    legend->addWidget(makeTag(tr("Measured on this PC"), "good"));
    auto* estimated = makeTag(tr("Estimated range"));
    estimated->setStyleSheet("color:#86c5ff;background:#1d2b38;");
    legend->addWidget(estimated);
    legend->addStretch();
    list->addLayout(legend);
    auto* inputs = new QHBoxLayout;
    inputs->setSpacing(15);
    auto* add = makeButton(tr("Check another card"), {}, "plus");
    connect(add, &QPushButton::clicked, this, [this] {
        bool accepted = false;
        const QString name = QInputDialog::getText(this, tr("Check another card"), tr("Graphics card name"), QLineEdit::Normal,
                                                   {}, &accepted).trimmed();
        if (!accepted || name.isEmpty()) return;
        extra_.push_back(name.toStdString());
        load();
    });
    inputs->addWidget(add);
    auto* import = makeButton(tr("Import a reference"), {}, "file");
    import->setToolTip(tr("A reference record or session report someone exported from Ludoris. It is stored as imported and "
                          "unverified."));
    connect(import, &QPushButton::clicked, this, [this] {
        const QString path = QFileDialog::getOpenFileName(this, tr("Import a reference"), {}, tr("Ludoris records (*.json)"));
        if (path.isEmpty() || !game_) return;
        setStatus(tr("Importing\xE2\x80\xA6"));
        AppController* c = &controller_;
        controller_.run(
            [c, game = *game_, file = std::filesystem::path(path.toStdWString())] {
                const auto result = analysis::importReference(c->store(), file, game);
                return result ? std::string() : result.error().userMessage;
            },
            [this](std::string error) {
                if (error.empty()) load();
                else setStatus(qs(error));
            });
    });
    inputs->addWidget(import);
    inputs->addStretch();
    list->addLayout(inputs);
    list->addStretch();
    row->addWidget(panel, 68);

    auto* side = makePanel();
    auto* column = panelLayout(side, 8);
    column->addWidget(makeLabel(tr("Fixed components"), "h2"));
    for (const auto& [name, value] : view.fixed) {
        column->addWidget(makeLabel(qs(name), "secondary"));
        column->addWidget(makeLabel(qs(value), {}, true));
        column->addWidget(makeRule());
    }
    column->addSpacing(8);
    column->addWidget(makeLabel(tr("What changes?"), "h3"));
    column->addWidget(makeLabel(qs(view.changes), "secondary", true));
    if (!view.missing.empty()) {
        column->addWidget(makeRule());
        column->addWidget(makeLabel(tr("Missing a result?"), "h3"));
        column->addWidget(makeLabel(qs(view.missing), "secondary", true));
    }
    column->addWidget(link(tr("Review my hardware"), to(Screen::Hardware, view.game)));
    column->addStretch();
    side->setFixedWidth(330);
    row->addWidget(side);
    body()->addLayout(row);
    body()->addStretch();
}

}  // namespace ludoris::desktop
