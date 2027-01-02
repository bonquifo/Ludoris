#include "flow_view.h"

#include "analysis/compare/comparison_service.h"
#include "desktop/pc3d/pc_view.h"
#include "theme.h"
#include "widgets.h"

#include <QButtonGroup>
#include <QComboBox>
#include <QFrame>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPointer>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <map>
#include <set>

namespace ludoris::desktop {

namespace {

using application::FlowPart;
using application::FlowValue;
using application::FlowView;

constexpr int kHeight = 470;

const FlowValue* reading(const FlowView& view, const char* part, const char* id) {
    const FlowPart* p = view.part(part);
    const FlowValue* v = p ? p->find(id) : nullptr;
    return v && v->status == MetricStatus::Ok && v->average ? v : nullptr;
}

QString shown(const FlowValue& v, bool peak = false) { return qs(application::flowValueText(v, peak)); }

// A throughput on a log scale from 100 KB/s (0) to 10 GB/s (1).
double throughput(double bytesPerSecond) {
    return std::clamp((std::log10(std::max(bytesPerSecond, 1.0)) - 5.0) / 5.0, 0.0, 1.0);
}

pc3d::CableMark flowing(double bytesPerSecond, const QString& label) {
    pc3d::CableMark mark;
    mark.label = label;
    mark.intensity = throughput(bytesPerSecond);
    mark.speed = bytesPerSecond < 1e4 ? 0.0 : 0.25 + 1.5 * mark.intensity;
    return mark;
}

QString bytesPerSecondText(double value) {
    FlowValue v;
    v.unit = "bytes_per_s";
    v.average = value;
    v.status = MetricStatus::Ok;
    return shown(v);
}

// What the drawing shows on its parts and cables for these figures.
pc3d::Marks marksFor(const FlowView& view, const pc3d::Scene& scene, bool power) {
    pc3d::Marks marks;
    marks.flow = true;
    const auto componentOf = [&view](const char* partId) {
        const FlowPart* p = view.part(partId);
        return p ? p->componentId : std::string();
    };
    const std::string cpu = componentOf("cpu"), gpu = componentOf("gpu"), memory = componentOf("memory"), disk = componentOf("disk");

    const auto note = [&marks](const std::string& id, const QString& text) {
        if (!id.empty() && !text.isEmpty()) marks.parts[id].note = text;
    };
    const auto tooltip = [&marks](const std::string& id, const FlowValue* v) {
        if (id.empty() || !v) return;
        QString line = QStringLiteral("%1: %2").arg(qs(v->label), shown(*v));
        if (!v->source.empty()) line += QStringLiteral(" (%1)").arg(qs(v->source));
        marks.parts[id].tooltip << line;
    };

    const auto* gpuBusy = reading(view, "gpu", "gpu.util");
    const auto* gpuPower = reading(view, "gpu", "gpu.power");
    const auto* cpuSystem = reading(view, "cpu", "cpu.system");
    const auto* cores = reading(view, "cpu", "cpu.cores");
    const auto* busiest = reading(view, "cpu", "cpu.busiest_thread");
    const auto* cpuPower = reading(view, "cpu", "cpu.power");
    const auto* vram = reading(view, "gpu", "gpu.vram");
    const auto* vramTotal = reading(view, "gpu", "gpu.vram_total");
    const auto* working = reading(view, "memory", "memory.working_set");
    const auto* available = reading(view, "memory", "memory.available");
    const auto* read = reading(view, "disk", "disk.read");
    const auto* toCard = reading(view, "pcie", "pcie.to_card");
    const auto* fromCard = reading(view, "pcie", "pcie.from_card");
    const auto* drawn = reading(view, "display", "display.drawn");
    const auto* onScreen = reading(view, "display", "display.shown");
    const auto* refresh = reading(view, "display", "display.refresh");

    if (power) {
        if (gpuPower) {
            const auto* limit = reading(view, "gpu", "gpu.power_limit");
            note(gpu, limit ? QObject::tr("%1 of %2 W limit, peak %3").arg(shown(*gpuPower)).arg(*limit->average, 0, 'f', 0).arg(shown(*gpuPower, true))
                            : QObject::tr("%1, peak %2").arg(shown(*gpuPower), shown(*gpuPower, true)));
            if (limit && *limit->average > 0) marks.parts[gpu].load = *gpuPower->average / *limit->average;
        } else {
            note(gpu, QObject::tr("power not measured"));
        }
        note(cpu, cpuPower ? QObject::tr("package %1, peak %2").arg(shown(*cpuPower), shown(*cpuPower, true))
                           : QObject::tr("power not measured"));
        tooltip(gpu, gpuPower);
        tooltip(cpu, cpuPower);
        for (const auto* id : {"gpu.held_power", "gpu.held_heat", "gpu.held_hardware"})
            if (const auto* v = reading(view, "gpu", id); v && *v->average > 0.5) {
                tooltip(gpu, v);
                marks.parts[gpu].warn = true;
                marks.parts[gpu].badge = QStringLiteral("%1 %2").arg(qs(v->label), shown(*v));
            }
    } else {
        if (cores) note(cpu, busiest ? QObject::tr("game %1 cores, busiest thread %2").arg(shown(*cores), shown(*busiest))
                                     : QObject::tr("game %1 cores").arg(shown(*cores)));
        if (cpuSystem) marks.parts[cpu].load = *cpuSystem->average / 100.0;
        if (gpuBusy) {
            note(gpu, vram && vramTotal
                          ? QObject::tr("%1 busy, %2 of %3").arg(shown(*gpuBusy), shown(*vram), shown(*vramTotal))
                          : QObject::tr("%1 busy").arg(shown(*gpuBusy)));
            marks.parts[gpu].load = *gpuBusy->average / 100.0;
        }
        if (working) note(memory, QObject::tr("game uses %1").arg(shown(*working)));
        if (working && available) marks.parts[memory].tooltip << QObject::tr("Still free: %1").arg(shown(*available));
        if (read) note(disk, QObject::tr("read %1 (all programs)").arg(shown(*read)));
        for (const auto* v : {gpuBusy, vram, gpuPower}) tooltip(gpu, v);
        for (const auto* v : {cpuSystem, cores, busiest}) tooltip(cpu, v);
        for (const auto* v : {working, available}) tooltip(memory, v);
        tooltip(disk, read);
    }

    // Cables, by what the scene draws.
    bool memorySaid = false;
    const std::string display = componentOf("display");
    for (const auto& cable : scene.cables) {
        using application::PcLinkKind;
        auto key = std::make_pair(cable.from, cable.to);
        if (cable.kind == PcLinkKind::Memory) {
            pc3d::CableMark mark;
            mark.measured = false;
            if (!memorySaid) mark.label = QObject::tr("bandwidth not measured");
            memorySaid = true;
            if (!power) marks.cables[key] = mark;
        } else if (cable.kind == PcLinkKind::Power) {
            if (cable.to == gpu && gpuPower) {
                pc3d::CableMark mark;
                mark.label = shown(*gpuPower);
                mark.intensity = std::clamp(*gpuPower->average / 450.0, 0.1, 1.0);
                mark.speed = 0.4 + mark.intensity;
                marks.cables[key] = mark;
            } else {
                pc3d::CableMark mark;
                mark.measured = false;
                mark.label = QObject::tr("not detectable");
                marks.cables[key] = mark;
            }
        } else if (power) {
            continue;
        } else if (cable.kind == PcLinkKind::Display && cable.from == gpu) {
            if (const auto* v = onScreen ? onScreen : drawn) {
                pc3d::CableMark mark;
                mark.label = refresh ? QObject::tr("%1 fps on %2").arg(shown(*v), shown(*refresh)) : QObject::tr("%1 fps").arg(shown(*v));
                mark.intensity = std::clamp(*v->average / 144.0, 0.15, 1.0);
                mark.speed = std::clamp(*v->average / 120.0, 0.2, 1.8);
                marks.cables[key] = mark;
            }
        } else if (cable.from == gpu && cable.kind == PcLinkKind::Pcie) {
            if (toCard || fromCard) {
                const double to = toCard ? *toCard->average : 0, from = fromCard ? *fromCard->average : 0;
                marks.cables[key] = flowing(to + from, QObject::tr("PCIe %1").arg(bytesPerSecondText(to + from)));
                marks.cables[key].reversed = to >= from;   // the trace is drawn from the card to the processor
            } else {
                pc3d::CableMark mark;
                mark.measured = false;
                mark.label = QObject::tr("not measured");
                marks.cables[key] = mark;
            }
        } else if (cable.from == disk && read) {
            marks.cables[key] = flowing(*read->average, shown(*read));
        }
    }

    // Over a game's recordings the summary decides what each part is called and coloured.
    if (view.judged) {
        for (const auto& m : view.marks)
            if (const std::string component = componentOf(m.partId.c_str()); !component.empty()) marks.parts[component].tooltip << qs(m.text);
        for (const auto& state : view.states) {
            const std::string component = componentOf(state.part.c_str());
            if (component.empty()) continue;
            using Kind = analysis::game::PartState::Kind;
            auto& mark = marks.parts[component];
            mark.bad = state.kind == Kind::Bottleneck || state.kind == Kind::WeakLink;
            mark.warn = state.kind == Kind::Below || state.kind == Kind::Watch;
            mark.badge = qs(state.brief.empty() ? state.text : state.brief);
            mark.tooltip << qs(state.text);
        }
        return marks;
    }

    // What set the pace, and what the findings point at.
    const std::string paceComponent = view.paceBy == "gpu" ? gpu : view.paceBy == "cpu" ? cpu : view.paceBy == "display_cap" ? display : "";
    if (!paceComponent.empty() && !power) marks.parts[paceComponent].badge = QObject::tr("Sets the pace");
    std::map<std::string, std::vector<const application::FlowMark*>> marked;
    for (const auto& m : view.marks)
        if (const std::string component = componentOf(m.partId.c_str()); !component.empty()) marked[component].push_back(&m);
    for (const auto& [component, list] : marked) {
        auto& mark = marks.parts[component];
        mark.warn = true;
        // Over several recordings the badge says in how many the most frequent finding was made.
        const application::FlowMark* often = nullptr;
        for (const auto* m : list)
            if (m->of > 0 && (!often || m->recordings > often->recordings)) often = m;
        const QString findings = often ? QObject::tr("finding in %1 of %2").arg(often->recordings).arg(often->of)
                                       : QObject::tr("%n finding(s)", nullptr, static_cast<int>(list.size()));
        mark.badge = mark.badge.isEmpty() ? findings : mark.badge + QStringLiteral(" \u00B7 ") + findings;
        for (const auto* m : list) mark.tooltip << qs(m->text);
    }
    return marks;
}

}  // namespace

// ---- the timeline ----

FlowStrip::FlowStrip(QWidget* parent) : QWidget(parent) {
    setFocusPolicy(Qt::StrongFocus);
    setCursor(Qt::CrossCursor);
    setFixedHeight(64);
    setAccessibleName(tr("Frame time over the recording"));
    setAccessibleDescription(tr("Drag to look at a stretch. Left and right move it, Shift with left or right resizes it."));
}

void FlowStrip::set(std::vector<application::FlowSecond> series, std::vector<std::pair<double, double>> intervals) {
    series_ = std::move(series);
    intervals_ = std::move(intervals);
    from_.reset();
    to_.reset();
    update();
}

void FlowStrip::setCursorSecond(int second) {
    cursor_ = second;
    update();
}

double FlowStrip::secondsAt(double x) const {
    return series_.empty() ? 0 : std::clamp(x / std::max(1, width()), 0.0, 1.0) * static_cast<double>(series_.size());
}

void FlowStrip::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.fillRect(rect(), theme::kPanel);
    if (series_.empty()) return;
    std::vector<double> ms;
    for (const auto& s : series_)
        if (s.frameMs) ms.push_back(*s.frameMs);
    if (ms.empty()) return;
    std::sort(ms.begin(), ms.end());
    const double top = std::max(1.0, ms[static_cast<std::size_t>(0.95 * static_cast<double>(ms.size() - 1))] * 1.6);
    const double count = static_cast<double>(series_.size());
    const auto xOf = [&](double seconds) { return seconds / count * width(); };
    const bool dragging = from_ && to_;
    if (!dragging && !(intervals_.size() == 1 && intervals_[0].first <= 0 && intervals_[0].second >= count - 1))
        for (const auto& [a, z] : intervals_) p.fillRect(QRectF(xOf(a), 0, std::max(2.0, xOf(z) - xOf(a)), height()), QColor(0xc0, 0xf5, 0x72, 40));
    const double bar = std::max(1.0, width() / count);
    for (const auto& s : series_) {
        if (!s.frameMs) continue;
        const double h = std::min(1.0, *s.frameMs / top) * (height() - 6);
        p.fillRect(QRectF(xOf(s.seconds - 1), height() - h, std::max(1.0, bar - (bar > 3 ? 1 : 0)), h),
                   *s.frameMs > top ? theme::kOrange : QColor(0x7c, 0x88, 0x90));
    }
    if (dragging) {
        const double a = std::min(*from_, *to_), z = std::max(*from_, *to_);
        p.fillRect(QRectF(xOf(a), 0, std::max(2.0, xOf(z) - xOf(a)), height()), QColor(0xc0, 0xf5, 0x72, 70));
    }
    if (cursor_ >= 0) p.fillRect(QRectF(xOf(cursor_), 0, std::max(2.0, bar), height()), QColor(0xc0, 0xf5, 0x72, 150));
    if (hasFocus()) {
        p.setPen(theme::kLime);
        p.drawRect(rect().adjusted(0, 0, -1, -1));
    }
}

void FlowStrip::mousePressEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton || series_.empty()) return;
    setFocus(Qt::MouseFocusReason);
    from_ = to_ = secondsAt(event->position().x());
    update();
}

void FlowStrip::mouseMoveEvent(QMouseEvent* event) {
    if (!(event->buttons() & Qt::LeftButton) || !from_) return;
    to_ = secondsAt(event->position().x());
    update();
}

void FlowStrip::mouseReleaseEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton || !from_ || !to_) return;
    double a = std::min(*from_, *to_), z = std::max(*from_, *to_);
    if (z - a < 1) {   // a click looks at the ten seconds around it
        a = std::max(0.0, a - 5);
        z = std::min(static_cast<double>(series_.size()), a + 10);
    }
    from_ = a;
    to_ = z;
    emit rangeChosen(std::floor(a), std::ceil(z));
}

void FlowStrip::keyPressEvent(QKeyEvent* event) {
    if (series_.empty() || (event->key() != Qt::Key_Left && event->key() != Qt::Key_Right)) return QWidget::keyPressEvent(event);
    const double count = static_cast<double>(series_.size());
    double a = from_ && to_ ? std::min(*from_, *to_) : 0, z = from_ && to_ ? std::max(*from_, *to_) : std::min(count, 10.0);
    const double step = event->key() == Qt::Key_Left ? -5 : 5;
    if (event->modifiers() & Qt::ShiftModifier) z = std::clamp(z + step, a + 1, count);
    else {
        const double length = z - a;
        a = std::clamp(a + step, 0.0, std::max(0.0, count - length));
        z = a + length;
    }
    from_ = a;
    to_ = z;
    update();
    emit rangeChosen(std::floor(a), std::ceil(z));
}

// ---- the panel ----

FlowPanel::FlowPanel(AppController& controller, QWidget* parent) : QWidget(parent), controller_(controller) {
    setObjectName("bare");
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(10);

    auto* head = new QHBoxLayout;
    head->setSpacing(10);
    head->addWidget(makeLabel(tr("System flow"), "h2"));
    source_ = new QComboBox;
    source_->setAccessibleName(tr("Recordings shown"));
    source_->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    source_->hide();
    connect(source_, &QComboBox::activated, this, [this](int index) {
        if (index <= 0 && pooledGame_) showGame(*pooledGame_, setup_);
        else if (index > 0 && index <= static_cast<int>(sources_.size())) showRecording(sources_[static_cast<std::size_t>(index - 1)]);
    });
    head->addWidget(source_);
    pace_ = makeLabel({}, "secondary", true);
    head->addWidget(pace_, 1);
    stretch_ = new QComboBox;
    stretch_->setAccessibleName(tr("Stretch of the recording"));
    stretch_->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    stretch_->setMinimumWidth(190);
    head->addWidget(stretch_);
    auto* segmented = new QFrame;
    segmented->setObjectName("segmented");
    segmented->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Maximum);
    auto* choices = new QHBoxLayout(segmented);
    choices->setContentsMargins(3, 3, 3, 3);
    choices->setSpacing(2);
    dataButton_ = makeButton(tr("Data"), "segment");
    powerButton_ = makeButton(tr("Power"), "segment");
    dataButton_->setAccessibleName(tr("Show how data moved"));
    powerButton_->setAccessibleName(tr("Show power use"));
    auto* pair = new QButtonGroup(this);
    for (auto* button : {dataButton_, powerButton_}) {
        button->setCheckable(true);
        pair->addButton(button);
        choices->addWidget(button);
    }
    dataButton_->setChecked(true);
    connect(dataButton_, &QPushButton::clicked, this, [this] {
        power_ = false;
        draw();
    });
    connect(powerButton_, &QPushButton::clicked, this, [this] {
        power_ = true;
        draw();
    });
    head->addWidget(segmented);
    layout->addLayout(head);

    status_ = makeLabel({}, "secondary", true);
    layout->addWidget(status_);

    auto* row = new QHBoxLayout;
    row->setSpacing(14);
    drawing_ = new pc3d::PcView;
    drawing_->setMinimumSize(420, kHeight);
    drawing_->setFixedHeight(kHeight);
    drawing_->setAccessibleName(tr("3D drawing of how work moved through the PC"));
    row->addWidget(drawing_, 1);
    narrative_ = new QScrollArea;
    narrative_->setWidgetResizable(true);
    narrative_->setFrameShape(QFrame::NoFrame);
    narrative_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    narrative_->viewport()->setAutoFillBackground(false);
    narrative_->setFixedSize(300, kHeight);
    narrative_->setAccessibleName(tr("Figures for each part"));
    row->addWidget(narrative_);
    layout->addLayout(row);
    connect(drawing_, &pc3d::PcView::failed, this, &FlowPanel::showWithoutDrawing);
    connect(drawing_, &pc3d::PcView::markChosen, this, &FlowPanel::openFindings);

    timeline_ = new QWidget;
    timeline_->setObjectName("bare");
    auto* line = new QHBoxLayout(timeline_);
    line->setContentsMargins(0, 0, 0, 0);
    line->setSpacing(10);
    strip_ = new FlowStrip;
    line->addWidget(strip_, 1);
    playButton_ = makeButton(tr("Play 4\u00D7"), {});
    playButton_->setAccessibleName(tr("Play the recording at four times speed"));
    playButton_->setCheckable(true);
    line->addWidget(playButton_);
    layout->addWidget(timeline_);
    timeline_->hide();

    step_ = new QTimer(this);
    step_->setInterval(250);   // one second of the recording, four times as fast
    connect(step_, &QTimer::timeout, this, &FlowPanel::playStep);
    connect(playButton_, &QPushButton::clicked, this, &FlowPanel::play);
    connect(strip_, &FlowStrip::rangeChosen, this, [this](double from, double to) {
        window_ = {application::FlowWindow::Kind::Range, from, to, {}};
        load();
    });
    connect(stretch_, &QComboBox::activated, this, [this](int index) {
        const QString key = stretch_->itemData(index).toString();
        if (key == "whole") window_ = {};
        else if (key == "slowest") window_ = {application::FlowWindow::Kind::Slowest, 0, 0, {}};
        else if (key.startsWith("rule:")) window_ = {application::FlowWindow::Kind::Finding, 0, 0, key.mid(5).toStdString()};
        else return;
        load();
    });
}

void FlowPanel::showWithoutDrawing() {
    drawing_->hide();
    status_->setText(tr("The 3D view needs Direct3D 11. The figures are listed below."));
    status_->show();
}

void FlowPanel::showRecording(const SessionId& session, const application::FlowWindow& window) {
    session_ = session;
    game_.reset();
    window_ = window;
    view_.reset();
    stretch_->clear();
    load();
}

void FlowPanel::showForInspection(application::FlowView view) {
    ++generation_;   // a load still running no longer counts
    loading_ = false;
    view_ = std::move(view);
    show(*view_);
}

void FlowPanel::setSources(const std::vector<std::pair<QString, SessionId>>& recordings) {
    source_->clear();
    sources_.clear();
    source_->addItem(tr("All recordings"));
    for (const auto& [name, session] : recordings) {
        source_->addItem(name);
        sources_.push_back(session);
    }
    source_->show();
}

void FlowPanel::selectSource(const SessionId& session) {
    for (std::size_t i = 0; i < sources_.size(); ++i)
        if (sources_[i] == session) {
            source_->setCurrentIndex(static_cast<int>(i + 1));
            showRecording(session);
        }
}

void FlowPanel::showGame(const GameId& game, const analysis::game::SetupChoice& setup) {
    pooledGame_ = game;
    source_->setCurrentIndex(0);
    game_ = game;
    session_.reset();
    setup_ = setup;
    view_.reset();
    stretch_->clear();
    load();
}

void FlowPanel::load() {
    play(false);
    const quint64 generation = ++generation_;
    loading_ = true;
    if (!view_) {
        status_->setText(tr("Reading the recordings\u2026"));
        status_->show();
    }
    AppController* controller = &controller_;
    struct FlowLoad {
        std::optional<application::FlowView> view;
        QString error;
    };
    // A page that is rebuilt replaces this panel while its load is still running, so the result checks it is still there.
    controller_.load(
        session_ ? Lane::Screens : Lane::Flow,
        [controller, session = session_, game = game_, setup = setup_, window = window_](storage::Store& reader) {
            FlowLoad out;
            if (session) (void)analysis::ensureAnalyzed(controller->store(), *session, &reader);
            else application::analyzePending(controller->store(), reader, *game);
            auto result = session ? application::loadFlow(reader, *session, window)
                                  : application::loadGameFlow(reader, *game, application::systemNow(), setup);
            if (result) out.view = std::move(result.value());
            else out.error = qs(result.error().userMessage);
            return out;
        },
        [this, self = QPointer<FlowPanel>(this), generation](FlowLoad found) {
            if (!self || generation != generation_) return;
            loading_ = false;
            if (found.view) {
                view_ = std::move(found.view);
                show(*view_);
            } else {
                status_->setText(found.error);
                status_->show();
            }
            emit loaded();
        });
}

void FlowPanel::show(const FlowView& view) {
    if (pc3d::PcView::unavailable()) showWithoutDrawing();
    else status_->hide();
    pace_->setText(qs(view.windowText) + (view.paceText.empty() ? QString() : QStringLiteral(" \u00B7 ") + qs(view.paceText)));
    stretch_->setVisible(session_.has_value());
    if (session_ && stretch_->count() == 0) {
        stretch_->addItem(tr("Whole recording"), "whole");
        stretch_->addItem(tr("Slowest moments"), "slowest");
        std::set<std::string> rules;
        for (const auto& m : view.marks)
            if (rules.insert(m.ruleId).second) stretch_->addItem(tr("While: %1").arg(qs(m.text)), "rule:" + qs(m.ruleId));
        stretch_->addItem(tr("Chosen stretch"), "range");
    }
    if (session_) {
        const QString key = window_.kind == application::FlowWindow::Kind::Whole      ? QStringLiteral("whole")
                            : window_.kind == application::FlowWindow::Kind::Slowest  ? QStringLiteral("slowest")
                            : window_.kind == application::FlowWindow::Kind::Finding  ? "rule:" + qs(window_.ruleId)
                                                                                      : QStringLiteral("range");
        stretch_->setCurrentIndex(stretch_->findData(key));
    }
    timeline_->setVisible(session_.has_value() && !view.series.empty());
    if (session_) strip_->set(view.series, view.intervals);
    draw();
    describe();
    focusFinding();
}

void FlowPanel::openFindings() {
    if (!session_ || !view_) return;   // the findings belong to one recording
    Destination d;
    d.screen = Screen::Findings;
    d.game = view_->game;
    d.session = view_->session;
    emit navigate(d);
}

// A stretch chosen by a finding brings the camera to the part the finding is about.
void FlowPanel::focusFinding() {
    if (pc3d::PcView::unavailable()) return;
    if (session_ && window_.kind == application::FlowWindow::Kind::Finding) {
        for (const auto& id : application::partsOfRule(window_.ruleId)) {
            const FlowPart* part = view_->part(id);
            if (!part || drawing_->scene().partIndex(part->componentId) < 0) continue;
            drawing_->focusPart(qs(part->componentId));
            focused_ = true;
            return;
        }
    }
    if (!focused_) return;
    focused_ = false;
    drawing_->selectPart({});
    drawing_->resetCamera();
}

void FlowPanel::draw() {
    if (!view_ || pc3d::PcView::unavailable()) return;
    pc3d::SceneOptions options;
    options.power = power_;
    if (!power_)
        for (const auto& core : view_->cores) options.coreBusy.push_back(core.averagePercent);
    pc3d::Scene scene = pc3d::buildScene(view_->model, options);
    const pc3d::Camera before = drawing_->camera();
    const bool sameShape = drawing_->scene().parts.size() == scene.parts.size();
    drawing_->setScene(std::move(scene));
    if (sameShape) drawing_->keepView(before);
    drawing_->setMarks(marksFor(*view_, drawing_->scene(), power_));
}

void FlowPanel::describe() {
    auto* content = new QWidget;
    content->setObjectName("bare");
    auto* list = new QVBoxLayout(content);
    list->setContentsMargins(0, 0, 6, 0);
    list->setSpacing(3);
    const auto& view = *view_;
    for (const auto& part : view.parts) {
        std::vector<const FlowValue*> found;
        QStringList missing;
        for (const auto& v : part.values) {
            if (v.status == MetricStatus::Ok && (v.average || v.unit == "text")) found.push_back(&v);
            else missing << qs(v.label);
        }
        if (found.empty() && part.id == "other") continue;
        auto* title = makeLabel(qs(part.title), "h3", true);
        title->setContentsMargins(0, 8, 0, 0);
        list->addWidget(title);
        if (view.judged)
            for (const auto& state : view.states) {
                if (state.part != part.id) continue;
                using Kind = analysis::game::PartState::Kind;
                auto* said = makeLabel(qs(state.text), "secondary", true);
                if (state.kind != Kind::Pace)
                    said->setStyleSheet("color:" + (state.kind == Kind::Bottleneck || state.kind == Kind::WeakLink ? theme::kRed : theme::kOrange).name());
                list->addWidget(said);
            }
        for (const auto* v : found) {
            QString text = QStringLiteral("%1: %2").arg(qs(v->label), shown(*v));
            if (v->maximum && v->average && v->unit != "text" && *v->maximum > *v->average * 1.02)
                text += tr(" (peak %1)").arg(shown(*v, true));
            auto* label = makeLabel(text, "secondary", true);
            QStringList why;
            if (!v->source.empty()) why << tr("Source: %1").arg(qs(v->source));
            if (!v->note.empty() && v->unit != "text") why << qs(v->note);
            label->setToolTip(why.join('\n'));
            label->setAccessibleDescription(why.join(". "));
            list->addWidget(label);
        }
        if (!missing.isEmpty()) list->addWidget(makeLabel(tr("Not measured: %1").arg(missing.join(", ")), "note", true));
        for (const auto& m : view.marks) {
            if (m.partId != part.id) continue;
            auto* mark = makeLabel(QStringLiteral("\u25B2 ") + qs(m.text), "secondary", true);
            mark->setStyleSheet("color:" + theme::kOrange.name());
            list->addWidget(mark);
            if (session_) {
                auto* open = makeButton(tr("Open finding"), "link");
                open->setAccessibleName(tr("Open the finding: %1").arg(qs(m.text)));
                connect(open, &QPushButton::clicked, this, [this] { openFindings(); });
                list->addWidget(open, 0, Qt::AlignLeft);
            }
        }
    }
    list->addStretch();
    narrative_->setWidget(content);
}

void FlowPanel::play(bool on) {
    if (on && view_ && !view_->series.empty()) {
        playing_ = 0;
        playButton_->setChecked(true);
        playButton_->setText(tr("Stop"));
        step_->start();
        return;
    }
    const bool was = playing_ >= 0;
    playing_ = -1;
    step_->stop();
    playButton_->setChecked(false);
    playButton_->setText(tr("Play 4\u00D7"));
    strip_->setCursorSecond(-1);
    if (was) draw();
}

void FlowPanel::playStep() {
    if (!view_ || playing_ < 0 || playing_ >= static_cast<int>(view_->series.size()) || !isVisible()) return play(false);
    const auto& second = view_->series[static_cast<std::size_t>(playing_)];
    strip_->setCursorSecond(playing_);
    ++playing_;
    // The figures of that second stand in for the averages; what was not read then keeps no value.
    FlowView moment = *view_;
    const auto set = [&moment](const char* part, const char* id, const std::optional<double>& value) {
        for (auto& p : moment.parts) {
            if (p.id != part) continue;
            for (auto& v : p.values) {
                if (v.id != id) continue;
                v.average = value;
                v.maximum = value;
                v.status = value ? MetricStatus::Ok : MetricStatus::NotCollected;
            }
        }
    };
    set("gpu", "gpu.util", second.gpuPercent);
    set("cpu", "cpu.cores", second.cpuCores);
    set("disk", "disk.read", second.diskBytesPerSecond);
    std::optional<double> fps;
    if (second.frameMs && *second.frameMs > 0) fps = 1000.0 / *second.frameMs;
    set("display", "display.shown", fps);
    moment.marks.clear();
    drawing_->setMarks(marksFor(moment, drawing_->scene(), power_));
}

}  // namespace ludoris::desktop
