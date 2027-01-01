#include "pc_view.h"

#include "desktop/theme.h"
#include "platform/log.h"

#include <QAccessible>
#include <QAccessibleWidget>
#include <QFile>
#include <QKeyEvent>
#include <QMatrix4x4>
#include <QPainter>
#include <QPainterPath>
#include <QPointer>
#include <QTimer>
#include <QVariantAnimation>
#include <QWheelEvent>

#include <rhi/qrhi.h>

#include <algorithm>
#include <array>
#include <cstring>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace ludoris::desktop::pc3d {
namespace {

using application::PcKind;

struct Rgba {
    float r, g, b, a;
};

struct ItemUniform {
    float offset[4];
    float color[4];
    float glow[4];
    float style[4];
};

struct FrameUniform {
    float viewProj[16];
    float eye[4];
    float keyDirection[4];
    float rimDirection[4];
    float sky[4];
    float ground[4];
    float clock[4];
};

Rgba rgba(const QColor& c, float a = 1) {
    return {static_cast<float>(c.redF()), static_cast<float>(c.greenF()), static_cast<float>(c.blueF()), a};
}

Rgba colorOf(Material material) {
    switch (material) {
        case Material::Board: return rgba(QColor(0x1a, 0x22, 0x24));
        case Material::Part: return rgba(QColor(0x2a, 0x31, 0x37));
        case Material::PartLight: return rgba(QColor(0x3b, 0x45, 0x4d));
        case Material::Metal: return rgba(QColor(0x8c, 0x96, 0x9e));
        case Material::Dark: return rgba(QColor(0x14, 0x18, 0x1b));
        case Material::Screen: return rgba(QColor(0x16, 0x26, 0x2e));
        case Material::Trace: return rgba(QColor(0x4a, 0x58, 0x52));
        case Material::Cable: return rgba(QColor(0x4b, 0x55, 0x5d));
        case Material::Accent: return rgba(theme::kLime);
        case Material::Warning: return rgba(theme::kOrange);
        case Material::Estimate: return rgba(theme::kBlue);
        case Material::Ghost: return rgba(QColor(0x8b, 0x94, 0x9b), 0.2f);
        case Material::Shadow: return {0, 0, 0, 0.5f};
    }
    return rgba(Qt::gray);
}

QShader shader(const QString& name) {
    QFile file(name);
    return file.open(QIODevice::ReadOnly) ? QShader::fromSerialized(file.readAll()) : QShader();
}

bool animationsAllowed() {
    BOOL on = TRUE;
    if (!SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &on, 0)) return true;
    return on != FALSE;
}

QString text(const std::string& s) { return QString::fromStdString(s); }

bool g_unavailable = false;

}  // namespace

// ---- labels, badges and the tooltip, painted over the drawing ----

class PcView::Overlay : public QWidget {
public:
    explicit Overlay(PcView* view) : QWidget(view), view_(*view) {
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setAttribute(Qt::WA_NoSystemBackground);
    }

    // The part whose amber-marked label is at this point, or -1.
    int markAt(const QPointF& at) const {
        for (const auto& [box, part] : marked_)
            if (box.contains(at)) return part;
        return -1;
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        placed_.clear();
        marked_.clear();
        if (view_.broken_) return;
        const Scene& scene = view_.scene_;
        if (scene.parts.empty()) return;

        // What the player is looking at is labelled first; labels that would cover one already there are left out.
        std::vector<int> order;
        if (view_.hovered_ >= 0) order.push_back(view_.hovered_);
        if (view_.selected_ >= 0) order.push_back(view_.selected_);
        const auto kindRank = [&scene](int i) {
            const Part& part = scene.parts[static_cast<std::size_t>(i)];
            switch (part.kind) {
                case PcKind::Processor: return 0;
                case PcKind::Graphics: return part.used ? 1 : 2;
                case PcKind::MemorySlot: return 3;
                case PcKind::Display: return 4;
                case PcKind::Drive: return 5;
                case PcKind::PowerSupply: return 6;
                case PcKind::Board: return 7;
            }
            return 8;
        };
        std::vector<int> rest(scene.parts.size());
        for (std::size_t i = 0; i < rest.size(); ++i) rest[i] = static_cast<int>(i);
        std::stable_sort(rest.begin(), rest.end(), [&](int a, int b) { return kindRank(a) < kindRank(b); });
        order.insert(order.end(), rest.begin(), rest.end());

        // Memory sticks share one label that says how many there are.
        int sticks = 0, firstStick = -1;
        for (std::size_t i = 0; i < scene.parts.size(); ++i) {
            const Part& part = scene.parts[i];
            if (part.kind != PcKind::MemorySlot || part.title.starts_with("Empty")) continue;
            if (firstStick < 0) firstStick = static_cast<int>(i);
            ++sticks;
        }

        // No label may cover the point another one marks.
        for (const Part& part : scene.parts) {
            QPointF at;
            if (part.kind != PcKind::Board && screen(part.anchor, at)) placed_.push_back(QRectF(at - QPointF(4, 4), QSizeF(8, 8)));
        }
        if (!screen(scene.bounds.center(), centre_)) centre_ = QRectF(rect()).center();
        if (!view_.moves())
            for (const Cable& cable : scene.cables) arrow(p, cable);   // under the labels

        // Where the processor is drawn: other labels stay off it, and its own does when there is room.
        chip_ = {};
        for (const Part& part : scene.parts) {
            if (part.kind != PcKind::Processor || !part.box.valid()) continue;
            const Vec3 lo = part.box.min, hi = part.box.max;
            for (int corner = 0; corner < 8; ++corner) {
                QPointF at;
                if (screen({corner & 1 ? hi.x : lo.x, corner & 2 ? hi.y : lo.y, corner & 4 ? hi.z : lo.z}, at))
                    chip_ = chip_.isNull() ? QRectF(at, QSizeF(1, 1)) : chip_.united(QRectF(at, QSizeF(1, 1)));
            }
        }

        std::vector<bool> done(scene.parts.size(), false);
        for (const int i : order) {
            if (done[static_cast<std::size_t>(i)]) continue;
            done[static_cast<std::size_t>(i)] = true;
            const Part& part = scene.parts[static_cast<std::size_t>(i)];
            const bool looked = i == view_.hovered_ || i == view_.selected_;
            if (part.kind == PcKind::MemorySlot && !looked && i != firstStick) continue;
            // Graphics built into the processor are named only when pointed at; the processor's label covers the chip.
            if (part.integrated && !looked && !view_.marks_.parts.contains(part.id)) continue;
            QString title = text(part.title);
            if (part.kind == PcKind::MemorySlot && i == firstStick && sticks > 1)
                title = QStringLiteral("%1 \u00D7 %2").arg(sticks).arg(title);
            label(p, part, i, title, looked);
        }
        said_.clear();
        for (const Cable& cable : scene.cables) cableLabel(p, cable);
        for (const Note& note : scene.notes) {
            QPointF at;
            if (!screen(note.anchor, at)) continue;
            const QFont font = theme::font(12);
            const QFontMetricsF metrics(font);
            QRectF box(at.x() - 4, at.y() - metrics.height(), metrics.horizontalAdvance(text(note.text)) + 8, metrics.height() + 4);
            // Moved up or down past labels already there.
            for (const double shift : {0.0, -22.0, 22.0, -44.0, 44.0, 66.0}) {
                if (!free(box.translated(0, shift))) continue;
                box.translate(0, shift);
                break;
            }
            placed_.push_back(box);
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(0x10, 0x13, 0x16, 215));
            p.drawRoundedRect(box, 4, 4);
            p.setFont(font);
            p.setPen(theme::kSecondary);
            p.drawText(box, Qt::AlignCenter, text(note.text));
        }
        tooltip(p);
    }

private:
    bool screen(const Vec3& world, QPointF& out) const {
        float x = 0, y = 0;
        if (!view_.camera_.project(world, static_cast<float>(width()), static_cast<float>(height()), x, y)) return false;
        out = {x, y};
        return true;
    }
    bool free(const QRectF& r) const {
        if (!QRectF(rect()).adjusted(2, 2, -2, -2).contains(r)) return false;
        for (const auto& other : placed_)
            if (other.intersects(r)) return false;
        return true;
    }

    void label(QPainter& p, const Part& part, int index, const QString& title, bool looked) {
        QPointF anchor;
        if (!screen(part.anchor + (index == view_.hovered_ ? part.lift * 3 : Vec3{}), anchor)) return;
        const auto found = view_.marks_.parts.find(part.id);
        const PartMark* mark = found == view_.marks_.parts.end() ? nullptr : &found->second;
        const QString note = mark && !mark->note.isEmpty() ? mark->note : text(part.note);
        const bool bad = mark && mark->bad;
        const bool warn = bad || !part.warning.empty() || (mark && mark->warn);
        const QColor alert = bad ? theme::kRed : theme::kOrange;
        const QString badge = mark ? mark->badge : QString();

        const QFont head = theme::font(13, QFont::DemiBold);
        QFont small = theme::font(11);
        small.setFamilies({QStringLiteral("Cascadia Mono"), QStringLiteral("Consolas")});
        const QFontMetricsF hm(head), sm(small);
        double wide = std::max(hm.horizontalAdvance(title), note.isEmpty() ? 0.0 : sm.horizontalAdvance(note));
        if (!badge.isEmpty()) wide = std::max(wide, sm.horizontalAdvance(badge));
        wide = std::min(wide, 260.0) + 18;
        double high = hm.height() + 10;
        if (!note.isEmpty()) high += sm.height();
        if (!badge.isEmpty()) high += sm.height() + 2;
        if (mark && mark->load) high += 9;

        // Outwards from the middle of the drawing first, so labels cover it as little as possible.
        const bool leftSide = anchor.x() < centre_.x();
        const auto beside = [&](bool left, double gap, double up) { return QPointF(left ? -wide - gap : gap, up); };
        const std::array<QPointF, 7> offsets{{beside(leftSide, 16, -high - 14), beside(leftSide, 56, -high / 2),
                                              beside(leftSide, 16, 10), beside(leftSide, 40, -high - 56),
                                              beside(!leftSide, 16, -high - 14), beside(!leftSide, 16, 10),
                                              {-wide / 2, -high - 40}}};
        // First a place that leaves the processor visible, then (for its own label or one pointed at) any free place.
        std::optional<QRectF> place;
        for (const auto& offset : offsets) {
            const QRectF box(anchor + offset, QSizeF(wide, high));
            if (!free(box) || box.intersects(chip_)) continue;
            place = box;
            break;
        }
        if (!place && (part.kind == PcKind::Processor || looked))
            for (const auto& offset : offsets) {
                const QRectF box(anchor + offset, QSizeF(wide, high));
                if (!free(box) && !(looked && &offset == &offsets.back())) continue;
                place = box;
                break;
            }
        if (place) {
            const QRectF box = *place;
            placed_.push_back(box);
            if (mark && (mark->warn || mark->bad)) marked_.emplace_back(box, index);
            p.setPen(QPen(QColor(0x6a, 0x75, 0x7d), 1));
            p.drawLine(anchor, QPointF(std::clamp(anchor.x(), box.left() + 6, box.right() - 6),
                                       box.center().y() < anchor.y() ? box.bottom() : box.top()));
            p.setBrush(warn ? alert : part.used ? theme::kLime : QColor(0xaf, 0xb9, 0xc1));
            p.setPen(Qt::NoPen);
            p.drawEllipse(anchor, 2.5, 2.5);
            p.setBrush(QColor(0x15, 0x18, 0x1b, 235));
            p.setPen(QPen(warn ? alert : looked ? theme::kLime : theme::kLine, 1));
            p.drawRoundedRect(box, 5, 5);
            double y = box.top() + 4 + hm.ascent();
            p.setFont(head);
            p.setPen(theme::kText);
            p.drawText(QPointF(box.left() + 9, y), hm.elidedText(title, Qt::ElideRight, wide - 16));
            y += hm.descent();
            p.setFont(small);
            if (!note.isEmpty()) {
                y += sm.height();
                p.setPen(theme::kSecondary);
                p.drawText(QPointF(box.left() + 9, y - sm.descent() + 1), sm.elidedText(note, Qt::ElideRight, wide - 16));
            }
            if (!badge.isEmpty()) {
                y += sm.height() + 2;
                p.setPen(warn ? alert : theme::kLime);
                p.drawText(QPointF(box.left() + 9, y - sm.descent() + 1), sm.elidedText(badge, Qt::ElideRight, wide - 16));
            }
            if (mark && mark->load) {
                const QRectF bar(box.left() + 9, box.bottom() - 9, wide - 18, 3);
                p.setPen(Qt::NoPen);
                p.setBrush(theme::kLine);
                p.drawRoundedRect(bar, 1.5, 1.5);
                p.setBrush(*mark->load > 0.9 ? theme::kOrange : theme::kLime);
                p.drawRoundedRect(QRectF(bar.topLeft(), QSizeF(bar.width() * std::clamp(*mark->load, 0.0, 1.0), 3)), 1.5, 1.5);
            }
        }
    }

    // With Windows' animations off, an arrowhead halfway along each busy cable says which way the data goes.
    void arrow(QPainter& p, const Cable& cable) {
        const auto found = view_.marks_.cables.find({cable.from, cable.to});
        if (found == view_.marks_.cables.end() || !found->second.measured || found->second.speed <= 0) return;
        if (cable.path.size() < 2) return;
        std::size_t longest = 0;
        for (std::size_t i = 1; i + 1 < cable.path.size(); ++i)
            if (length(cable.path[i + 1] - cable.path[i]) > length(cable.path[longest + 1] - cable.path[longest])) longest = i;
        QPointF from, to;
        if (!screen(cable.path[longest], from) || !screen(cable.path[longest + 1], to)) return;
        if (found->second.reversed) std::swap(from, to);
        const QPointF by = to - from;
        const double span = std::hypot(by.x(), by.y());
        if (span < 12) return;
        const QPointF along = by / span, across(-along.y(), along.x()), middle = (from + to) / 2;
        QPainterPath head;
        head.moveTo(middle + along * 7);
        head.lineTo(middle - along * 5 + across * 6);
        head.lineTo(middle - along * 5 - across * 6);
        head.closeSubpath();
        p.fillPath(head, found->second.warn ? theme::kOrange : theme::kLime);
    }

    void cableLabel(QPainter& p, const Cable& cable) {
        const auto found = view_.marks_.cables.find({cable.from, cable.to});
        const CableMark* mark = found == view_.marks_.cables.end() ? nullptr : &found->second;
        const QString label = mark && !mark->label.isEmpty() ? mark->label : view_.marks_.flow ? QString() : text(cable.label);
        if (label.isEmpty() || said_.contains(label)) return;
        QPointF at;
        if (!screen(cable.anchor, at)) return;
        QFont small = theme::font(11);
        small.setFamilies({QStringLiteral("Cascadia Mono"), QStringLiteral("Consolas")});
        const QFontMetricsF m(small);
        const QRectF box(at.x() - m.horizontalAdvance(label) / 2 - 6, at.y() - m.height() / 2 - 2, m.horizontalAdvance(label) + 12,
                         m.height() + 4);
        if (!free(box)) return;
        placed_.push_back(box);
        said_ << label;
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(0x10, 0x13, 0x16, 215));
        p.drawRoundedRect(box, 4, 4);
        p.setFont(small);
        p.setPen(mark && mark->warn ? theme::kOrange : mark && !mark->measured ? QColor(0x80, 0x88, 0x8e) : theme::kSecondary);
        p.drawText(box, Qt::AlignCenter, label);
    }

    void tooltip(QPainter& p) {
        const int i = view_.hovered_;
        if (i < 0 || i >= static_cast<int>(view_.scene_.parts.size()) || view_.dragging_) return;
        const Part& part = view_.scene_.parts[static_cast<std::size_t>(i)];
        QStringList lines;
        for (std::size_t n = 0; n < part.lines.size() && n < 3; ++n) lines << text(part.lines[n]);
        const auto found = view_.marks_.parts.find(part.id);
        if (found != view_.marks_.parts.end()) lines << found->second.tooltip;
        if (!part.warning.empty()) lines << text(part.warning);
        if (part.holdsGame) lines << QObject::tr("This game is on this drive");
        if (part.used) lines << QObject::tr("Recordings are made on this card");

        const QFont head = theme::font(13, QFont::DemiBold), body = theme::font(12);
        const QFontMetricsF hm(head), bm(body);
        double wide = hm.horizontalAdvance(text(part.title));
        for (const auto& line : lines) wide = std::max(wide, bm.horizontalAdvance(line));
        wide = std::min(wide, 380.0) + 24;
        const double high = hm.height() + bm.height() * lines.size() + 18;
        QPointF at = view_.pointer_.isNull() ? QPointF(16, 16) : view_.pointer_ + QPointF(18, 18);
        at.setX(std::clamp(at.x(), 4.0, std::max(4.0, width() - wide - 4)));
        at.setY(std::clamp(at.y(), 4.0, std::max(4.0, height() - high - 4)));
        const QRectF box(at, QSizeF(wide, high));
        p.setBrush(QColor(0x19, 0x1d, 0x20, 248));
        p.setPen(QPen(theme::kLime, 1));
        p.drawRoundedRect(box, 6, 6);
        double y = box.top() + 9 + hm.ascent();
        p.setFont(head);
        p.setPen(theme::kText);
        p.drawText(QPointF(box.left() + 12, y), text(part.title));
        y += hm.descent();
        p.setFont(body);
        p.setPen(theme::kSecondary);
        for (const auto& line : lines) {
            y += bm.height();
            p.drawText(QPointF(box.left() + 12, y - bm.descent()), bm.elidedText(line, Qt::ElideRight, wide - 20));
        }
    }

    PcView& view_;
    std::vector<QRectF> placed_;
    QStringList said_;     // cable labels already drawn
    QPointF centre_;       // the middle of the drawing on screen
    QRectF chip_;          // the processor on screen
    std::vector<std::pair<QRectF, int>> marked_;   // labels with an amber mark: where, and whose
};

// ---- screen readers ----

namespace {

// One part of the drawing, as a child of the view.
class PartAccessible : public QAccessibleInterface {
public:
    PartAccessible(PcView* view, int index) : view_(view), index_(index) {}

    bool isValid() const override { return view_ && index_ < static_cast<int>(view_->scene().parts.size()); }
    QObject* object() const override { return nullptr; }
    QAccessibleInterface* parent() const override { return view_ ? QAccessible::queryAccessibleInterface(view_) : nullptr; }
    QAccessibleInterface* child(int) const override { return nullptr; }
    int childCount() const override { return 0; }
    int indexOfChild(const QAccessibleInterface*) const override { return -1; }
    QAccessibleInterface* childAt(int, int) const override { return nullptr; }
    QString text(QAccessible::Text which) const override {
        if (!isValid()) return {};
        const Part& part = view_->scene().parts[static_cast<std::size_t>(index_)];
        if (which == QAccessible::Name) return QString::fromStdString(part.title);
        if (which != QAccessible::Description) return {};
        QStringList lines;
        for (const auto& line : part.lines) lines << QString::fromStdString(line);
        if (!part.warning.empty()) lines << QString::fromStdString(part.warning);
        return lines.join(QStringLiteral(". "));
    }
    void setText(QAccessible::Text, const QString&) override {}
    QRect rect() const override {
        if (!isValid()) return {};
        const QRect area = view_->partArea(index_);
        return QRect(view_->mapToGlobal(area.topLeft()), area.size());
    }
    QAccessible::Role role() const override { return QAccessible::ListItem; }
    QAccessible::State state() const override {
        QAccessible::State state;
        state.focusable = true;
        state.selectable = true;
        if (isValid()) {
            state.focused = view_->hasFocus() && view_->pointedPart() == index_;
            state.selected = view_->chosenPart() == index_;
            state.invisible = !view_->isVisible();
        }
        return state;
    }

private:
    QPointer<PcView> view_;
    int index_;
};

// The drawing as a list of its parts, in the order Tab walks them.
class PcAccessible : public QAccessibleWidget {
public:
    explicit PcAccessible(PcView* view) : QAccessibleWidget(view, QAccessible::List) {}
    ~PcAccessible() override {
        for (const auto id : children_) QAccessible::deleteAccessibleInterface(id);
    }

    int childCount() const override { return static_cast<int>(view()->scene().parts.size()); }
    QAccessibleInterface* child(int index) const override {
        if (index < 0 || index >= childCount()) return nullptr;
        while (static_cast<int>(children_.size()) <= index)
            children_.push_back(QAccessible::registerAccessibleInterface(
                new PartAccessible(view(), static_cast<int>(children_.size()))));
        return QAccessible::accessibleInterface(children_[static_cast<std::size_t>(index)]);
    }
    int indexOfChild(const QAccessibleInterface* child) const override {
        for (std::size_t i = 0; i < children_.size(); ++i)
            if (QAccessible::accessibleInterface(children_[i]) == child) return static_cast<int>(i);
        return -1;
    }
    QAccessibleInterface* childAt(int x, int y) const override {
        for (int i = childCount() - 1; i >= 0; --i)
            if (view()->partArea(i).contains(view()->mapFromGlobal(QPoint(x, y)))) return child(i);
        return nullptr;
    }

private:
    PcView* view() const { return static_cast<PcView*>(widget()); }
    mutable std::vector<QAccessible::Id> children_;
};

QAccessibleInterface* accessibleDrawing(const QString&, QObject* object) {
    auto* view = qobject_cast<PcView*>(object);
    return view ? new PcAccessible(view) : nullptr;
}

}  // namespace

// ---- the view ----

PcView::PcView(QWidget* parent) : QRhiWidget(parent) {
    setApi(Api::Direct3D11);
    setSampleCount(4);
    setFocusPolicy(Qt::StrongFocus);
    setMouseTracking(true);
    setAccessibleName(tr("3D drawing of this PC"));
    setAccessibleDescription(tr("Tab steps through the parts, Enter shows one, the arrow keys turn the drawing."));
    overlay_ = new Overlay(this);
    clock_ = new QTimer(this);
    // 15 frames a second: each one makes Qt present the whole window, and at 30 that cost about 1.5 % of a core.
    clock_->setInterval(66);
    connect(clock_, &QTimer::timeout, this, [this] {
        if (visibleRegion().isEmpty()) return;   // scrolled out of sight
        seconds_ += 0.066;
        update();
    });
    static const bool registered = (QAccessible::installFactory(accessibleDrawing), true);
    Q_UNUSED(registered)
    connect(this, &QRhiWidget::renderFailed, this, [this] {
        if (broken_) return;
        broken_ = true;
        g_unavailable = true;
        logWarn("ui", "The 3D view needs Direct3D 11, which could not be started");
        updateAnimation();
        emit failed();
    });
}

PcView::~PcView() = default;

bool PcView::unavailable() { return g_unavailable; }

void PcView::failForInspection() { emit renderFailed(); }

void PcView::stillForInspection(bool still) {
    still_ = still;
    updateAnimation();
    changed();
}

bool PcView::animating() const { return clock_->isActive(); }

bool PcView::moves() const { return !still_ && animationsAllowed(); }

void PcView::setScene(Scene scene) {
    scene_ = std::move(scene);
    hovered_ = selected_ = -1;
    cameraMoved_ = false;
    camera_ = fitCamera(scene_.bounds, height() > 0 ? static_cast<float>(width()) / height() : 1.6f);
    fitDistance_ = camera_.distance;
    geometryDirty_ = true;
    changed();
}

void PcView::keepView(const Camera& camera) {
    camera_ = camera;
    cameraMoved_ = true;
    changed();
}

void PcView::setMarks(Marks marks) {
    marks_ = std::move(marks);
    updateAnimation();
    changed();
}

QString PcView::selectedPart() const {
    return selected_ >= 0 ? text(scene_.parts[static_cast<std::size_t>(selected_)].id) : QString();
}

QRect PcView::partArea(int index) const {
    if (index < 0 || index >= static_cast<int>(scene_.parts.size())) return {};
    const Box& box = scene_.parts[static_cast<std::size_t>(index)].box;
    if (!box.valid()) return {};
    QRectF area;
    for (int corner = 0; corner < 8; ++corner) {
        float x = 0, y = 0;
        const Vec3 at{corner & 1 ? box.max.x : box.min.x, corner & 2 ? box.max.y : box.min.y, corner & 4 ? box.max.z : box.min.z};
        if (!camera_.project(at, static_cast<float>(width()), static_cast<float>(height()), x, y)) continue;
        const QRectF point(x, y, 1, 1);
        area = area.isNull() ? point : area.united(point);
    }
    return area.toAlignedRect();
}

void PcView::selectPart(const QString& id) {
    selected_ = id.isEmpty() ? -1 : scene_.partIndex(id.toStdString());
    changed();
}

void PcView::focusPart(const QString& id) {
    const int index = scene_.partIndex(id.toStdString());
    if (index < 0) return;
    selected_ = index;
    Camera goal = camera_;
    goal.target = scene_.parts[static_cast<std::size_t>(index)].box.center();
    goal.distance = fitDistance_ * 0.6f;
    cameraMoved_ = true;
    easeTo(goal);
}

void PcView::resetCamera() {
    cameraMoved_ = false;
    const Camera goal = fitCamera(scene_.bounds, height() > 0 ? static_cast<float>(width()) / height() : 1.6f);
    fitDistance_ = goal.distance;
    easeTo(goal);
}

void PcView::easeTo(const Camera& goal) {
    if (ease_) ease_->stop();
    if (!moves() || !isVisible()) {
        camera_ = goal;
        changed();
        return;
    }
    if (!ease_) {
        ease_ = new QVariantAnimation(this);
        ease_->setDuration(320);
        ease_->setEasingCurve(QEasingCurve::InOutCubic);
    }
    ease_->disconnect(this);
    const Camera from = camera_;
    connect(ease_, &QVariantAnimation::valueChanged, this, [this, from, goal](const QVariant& value) {
        const float t = value.toFloat();
        camera_.yaw = from.yaw + (goal.yaw - from.yaw) * t;
        camera_.pitch = from.pitch + (goal.pitch - from.pitch) * t;
        camera_.distance = from.distance + (goal.distance - from.distance) * t;
        camera_.target = from.target + (goal.target - from.target) * t;
        changed();
    });
    ease_->setStartValue(0.0f);
    ease_->setEndValue(1.0f);
    ease_->start();
}

void PcView::setPaused(bool paused) {
    if (paused_ == paused) return;
    paused_ = paused;
    updateAnimation();
    changed();
}

void PcView::changed() {
    itemsStale_ = true;
    if (paused_ && !(window() && window()->isActiveWindow())) return;
    overlay_->update();
    update();
}

void PcView::updateAnimation() {
    bool moving = false;
    for (const auto& [key, mark] : marks_.cables) moving = moving || (mark.speed > 0 && mark.measured);
    const bool run = moving && !broken_ && !paused_ && isVisible() && window() && window()->isActiveWindow() &&
                     !window()->isMinimized() && moves();
    if (run && !clock_->isActive()) clock_->start();
    if (!run) clock_->stop();
}

void PcView::showEvent(QShowEvent* event) {
    QRhiWidget::showEvent(event);
    updateAnimation();
    changed();
}

void PcView::hideEvent(QHideEvent* event) {
    clock_->stop();
    releaseResources();   // made again the next time a frame is drawn
    QRhiWidget::hideEvent(event);
}

void PcView::changeEvent(QEvent* event) {
    QRhiWidget::changeEvent(event);
    if (event->type() == QEvent::ActivationChange) {
        updateAnimation();
        changed();
    }
}

void PcView::resizeEvent(QResizeEvent* event) {
    QRhiWidget::resizeEvent(event);
    overlay_->setGeometry(rect());
    if (!scene_.parts.empty()) {
        const Camera fit = fitCamera(scene_.bounds, height() > 0 ? static_cast<float>(width()) / height() : 1.6f);
        fitDistance_ = fit.distance;
        if (!cameraMoved_) camera_ = fit;
    }
    changed();
}

// ---- Direct3D ----

void PcView::buildGeometry() {
    vertices_.clear();
    draws_.clear();
    const auto range = [this](std::size_t first, int part, int cable, Material material, int layer, float level = -1) {
        if (vertices_.size() == first) return;
        // Neighbours that look the same are drawn together: a draw call costs more than the triangles in it.
        if (!draws_.empty()) {
            Draw& last = draws_.back();
            if (last.first + last.count == first && last.part == part && last.cable == cable && last.material == material &&
                last.layer == layer && last.level == level) {
                last.count = static_cast<quint32>(vertices_.size()) - last.first;
                return;
            }
        }
        draws_.push_back({static_cast<quint32>(first), static_cast<quint32>(vertices_.size() - first), part, cable, material, layer,
                          level});
    };
    for (int layer = 0; layer < 3; ++layer)
        for (const Prim& prim : scene_.prims) {
            const bool shadow = prim.shape == Shape::Shadow;
            if (layer == 0 && !shadow) continue;
            if (layer == 1 && shadow) continue;
            if (layer == 2 && (shadow || prim.shape == Shape::Tube)) continue;
            const std::size_t first = vertices_.size();
            if (layer == 2) appendEdges(prim, vertices_);
            else appendTriangles(prim, vertices_);
            range(first, prim.part, prim.cable, prim.material, layer == 1 && prim.material == Material::Ghost ? 4 : layer, prim.level);
        }
    // The outline of each part, drawn when it is pointed at or chosen (layer 3).
    for (std::size_t i = 0; i < scene_.parts.size(); ++i) {
        const std::size_t first = vertices_.size();
        Box box = scene_.parts[i].box;
        if (box.valid()) {
            box.min = box.min - Vec3{2, 2, 2};
            box.max = box.max + Vec3{2, 2, 2};
        }
        appendBoxEdges(box, vertices_);
        range(first, static_cast<int>(i), -1, Material::Accent, 3);
    }
}

void PcView::initialize(QRhiCommandBuffer*) {
    if (rhi_ != rhi()) {
        releaseResources();
        rhi_ = rhi();
    }
}

void PcView::releaseResources() {
    solid_.reset();
    blended_.reset();
    lines_.reset();
    bindings_.reset();
    vertexBuffer_.reset();
    frameBuffer_.reset();
    itemBuffer_.reset();
    geometryDirty_ = true;
    itemsStale_ = true;
}

void PcView::render(QRhiCommandBuffer* cb) {
    if (!rhi_) rhi_ = rhi();
    if (!rhi_ || broken_) return;
    QRhiResourceUpdateBatch* updates = rhi_->nextResourceUpdateBatch();

    if (geometryDirty_) {
        buildGeometry();
        geometryDirty_ = false;
        itemsStale_ = true;
        solid_.reset();
        bindings_.reset();
        vertexBuffer_.reset();
        if (!vertices_.empty()) {
            vertexBuffer_.reset(rhi_->newBuffer(QRhiBuffer::Immutable, QRhiBuffer::VertexBuffer,
                                                static_cast<quint32>(vertices_.size() * sizeof(Vertex))));
            vertexBuffer_->create();
            updates->uploadStaticBuffer(vertexBuffer_.get(), vertices_.data());
        }
    }

    if (vertexBuffer_ && !solid_) {
        itemStride_ = rhi_->ubufAligned(sizeof(ItemUniform));
        frameBuffer_.reset(rhi_->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::UniformBuffer, sizeof(FrameUniform)));
        itemBuffer_.reset(rhi_->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::UniformBuffer,
                                          itemStride_ * static_cast<quint32>(draws_.size() + 1)));
        frameBuffer_->create();
        itemBuffer_->create();
        bindings_.reset(rhi_->newShaderResourceBindings());
        const auto stages = QRhiShaderResourceBinding::VertexStage | QRhiShaderResourceBinding::FragmentStage;
        bindings_->setBindings({QRhiShaderResourceBinding::uniformBuffer(0, stages, frameBuffer_.get()),
                                QRhiShaderResourceBinding::uniformBufferWithDynamicOffset(1, stages, itemBuffer_.get(),
                                                                                          sizeof(ItemUniform))});
        bindings_->create();

        const QShader vs = shader(QStringLiteral(":/pc3d/pc.vert.qsb"));
        const QShader fs = shader(QStringLiteral(":/pc3d/pc.frag.qsb"));
        const auto pipeline = [&](QRhiGraphicsPipeline::Topology topology, bool blend, bool depthWrite) {
            std::unique_ptr<QRhiGraphicsPipeline> p(rhi_->newGraphicsPipeline());
            p->setShaderStages({{QRhiShaderStage::Vertex, vs}, {QRhiShaderStage::Fragment, fs}});
            QRhiVertexInputLayout layout;
            layout.setBindings({{sizeof(Vertex)}});
            layout.setAttributes({{0, 0, QRhiVertexInputAttribute::Float3, 0},
                                  {0, 1, QRhiVertexInputAttribute::Float3, 3 * sizeof(float)},
                                  {0, 2, QRhiVertexInputAttribute::Float2, 6 * sizeof(float)}});
            p->setVertexInputLayout(layout);
            p->setShaderResourceBindings(bindings_.get());
            p->setRenderPassDescriptor(renderTarget()->renderPassDescriptor());
            p->setSampleCount(renderTarget()->sampleCount());
            p->setTopology(topology);
            p->setDepthTest(true);
            p->setDepthOp(QRhiGraphicsPipeline::LessOrEqual);
            p->setDepthWrite(depthWrite);
            if (blend) {
                QRhiGraphicsPipeline::TargetBlend over;   // premultiplied "over"
                over.enable = true;
                p->setTargetBlends({over});
            }
            if (!vs.isValid() || !fs.isValid() || !p->create()) return std::unique_ptr<QRhiGraphicsPipeline>();
            return p;
        };
        solid_ = pipeline(QRhiGraphicsPipeline::Triangles, false, true);
        blended_ = pipeline(QRhiGraphicsPipeline::Triangles, true, false);
        lines_ = pipeline(QRhiGraphicsPipeline::Lines, true, false);
        if (!solid_ || !blended_ || !lines_) {
            updates->release();
            emit renderFailed();
            return;
        }
    }

    const QSize size = renderTarget()->pixelSize();
    const QColor clear = theme::kBg;
    if (solid_) {
        QMatrix4x4 projection, view;
        projection.perspective(camera_.fovY, static_cast<float>(size.width()) / std::max(1, size.height()), 10.0f, 20000.0f);
        const Vec3 eye = camera_.eye();
        view.lookAt({eye.x, eye.y, eye.z}, {camera_.target.x, camera_.target.y, camera_.target.z}, {0, 1, 0});
        const QMatrix4x4 matrix = rhi_->clipSpaceCorrMatrix() * projection * view;
        FrameUniform frame{};
        std::memcpy(frame.viewProj, matrix.constData(), sizeof(frame.viewProj));
        const auto set = [](float (&target)[4], float x, float y, float z, float w = 0) {
            target[0] = x;
            target[1] = y;
            target[2] = z;
            target[3] = w;
        };
        set(frame.eye, eye.x, eye.y, eye.z);
        set(frame.keyDirection, -0.45f, 0.75f, 0.55f);
        set(frame.rimDirection, 0.85f, 0.3f, -0.25f);
        set(frame.sky, 0.74f, 0.79f, 0.86f);
        set(frame.ground, 0.34f, 0.33f, 0.34f);
        set(frame.clock, static_cast<float>(seconds_), 0, 0);
        updates->updateDynamicBuffer(frameBuffer_.get(), 0, sizeof(frame), &frame);

        const auto partAtIndex = [this](int i) -> const Part* {
            return i >= 0 && i < static_cast<int>(scene_.parts.size()) ? &scene_.parts[static_cast<std::size_t>(i)] : nullptr;
        };
        // A frame of the animation only moves the clock: what each draw looks like is kept from before.
        if (itemsStale_) order_.clear();
        for (std::size_t i = 0; itemsStale_ && i < draws_.size(); ++i) {
            const Draw& draw = draws_[i];
            const Part* part = partAtIndex(draw.part);
            const bool hovered = draw.part >= 0 && draw.part == hovered_;
            const bool chosen = draw.part >= 0 && draw.part == selected_;
            if (draw.layer == 3 && !hovered && !chosen) continue;
            Rgba color = colorOf(draw.material);
            Rgba glow{0, 0, 0, 0};
            float style[4] = {0, 0, 0, 0};
            if (draw.material == Material::Accent) glow = {color.r, color.g, color.b, 0.45f};
            if (draw.material == Material::Screen) glow = {0.25f, 0.55f, 0.6f, 0.06f};
            if (draw.level >= 0 && draw.layer == 1) {   // a core's tile: darker when idle, lime then amber when busy
                const Rgba busy = rgba(draw.level > 0.9f ? theme::kOrange : theme::kLime);
                const float t = 0.08f + 0.92f * draw.level;
                color = {color.r + (busy.r - color.r) * t, color.g + (busy.g - color.g) * t, color.b + (busy.b - color.b) * t, 1};
                glow = {busy.r, busy.g, busy.b, 0.35f * draw.level};
            }
            if (draw.layer == 0) style[0] = 2;
            if (draw.layer == 2) {
                style[0] = 3;
                color = rgba(QColor(0x5b, 0x66, 0x6e), 0.55f);
                if (part && !part->warning.empty()) color = rgba(theme::kOrange, 0.8f);
                if (part)
                    if (const auto found = marks_.parts.find(part->id); found != marks_.parts.end() && (found->second.bad || found->second.warn))
                        color = rgba(found->second.bad ? theme::kRed : theme::kOrange, 0.9f);
            }
            if (draw.layer == 3) {
                style[0] = 3;
                color = rgba(theme::kLime, hovered ? 1.0f : 0.7f);
            }
            if (draw.layer == 1 && (hovered || chosen)) {
                const Rgba lime = rgba(theme::kLime);
                glow = {lime.r, lime.g, lime.b, draw.material == Material::Accent ? 0.6f : hovered ? 0.07f : 0.05f};
            }
            if (draw.cable >= 0 && draw.cable < static_cast<int>(scene_.cables.size())) {
                const Cable& cable = scene_.cables[static_cast<std::size_t>(draw.cable)];
                const auto found = marks_.cables.find({cable.from, cable.to});
                if (found != marks_.cables.end()) {
                    const CableMark& mark = found->second;
                    if (!mark.measured) {
                        style[0] = 4;
                        color = rgba(QColor(0x6b, 0x73, 0x79));
                    } else {
                        const Rgba accent = rgba(mark.warn ? theme::kOrange : theme::kLime);
                        const float level = static_cast<float>(std::clamp(mark.intensity, 0.0, 1.0));
                        color = {color.r + (accent.r - color.r) * level * 0.45f, color.g + (accent.g - color.g) * level * 0.45f,
                                 color.b + (accent.b - color.b) * level * 0.45f, 1};
                        glow = {accent.r, accent.g, accent.b, 0.0f};
                        if (mark.speed > 0) {
                            style[0] = 1;
                            style[1] = static_cast<float>(mark.reversed ? -mark.speed : mark.speed);
                            style[2] = 64;
                        } else {
                            glow.a = level * 0.25f;
                        }
                    }
                }
            }
            ItemUniform item{};
            const Vec3 lift = part && hovered && draw.layer != 0 ? part->lift * 3.0f : Vec3{};
            set(item.offset, lift.x, lift.y, lift.z);
            set(item.color, color.r, color.g, color.b, color.a);
            set(item.glow, glow.r, glow.g, glow.b, glow.a);
            set(item.style, style[0], style[1], style[2], style[3]);
            updates->updateDynamicBuffer(itemBuffer_.get(), static_cast<quint32>(i) * itemStride_, sizeof(item), &item);
            order_.push_back(static_cast<quint32>(i));
        }
        itemsStale_ = false;
    }

    cb->beginPass(renderTarget(), clear, {1.0f, 0}, updates);
    if (solid_) {
        cb->setViewport(QRhiViewport(0, 0, static_cast<float>(size.width()), static_cast<float>(size.height())));
        const QRhiCommandBuffer::VertexInput input(vertexBuffer_.get(), 0);
        // Solids first, so the shadows and lines blend over finished surfaces.
        const std::array<std::pair<int, QRhiGraphicsPipeline*>, 5> passes{
            {{1, solid_.get()}, {0, blended_.get()}, {4, blended_.get()}, {2, lines_.get()}, {3, lines_.get()}}};
        for (const auto& [layer, pipeline] : passes) {
            cb->setGraphicsPipeline(pipeline);
            cb->setVertexInput(0, 1, &input);
            for (const quint32 i : order_) {
                const Draw& draw = draws_[i];
                if (draw.layer != layer) continue;
                const QRhiCommandBuffer::DynamicOffset offset(1, i * itemStride_);
                cb->setShaderResources(bindings_.get(), 1, &offset);
                cb->draw(draw.count, 1, draw.first);
            }
        }
    }
    cb->endPass();   // the labels are a layer of their own, painted only when something in them changes
}

// ---- pointer and keys ----

int PcView::partAt(const QPointF& position) const {
    Vec3 origin, direction;
    camera_.ray(static_cast<float>(position.x()), static_cast<float>(position.y()), static_cast<float>(width()),
                static_cast<float>(height()), origin, direction);
    return pickPart(scene_, origin, direction);
}

void PcView::setHovered(int part) {
    if (hovered_ == part) {
        overlay_->update();
        return;
    }
    hovered_ = part;
    setCursor(part >= 0 ? Qt::PointingHandCursor : Qt::ArrowCursor);
    changed();
}

void PcView::mousePressEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton) return;
    setFocus(Qt::MouseFocusReason);
    pressed_ = pointer_ = event->position();
    dragging_ = true;
    moved_ = false;
}

void PcView::mouseMoveEvent(QMouseEvent* event) {
    const QPointF at = event->position();
    if (dragging_) {
        const QPointF by = at - pointer_;
        if (!moved_ && (at - pressed_).manhattanLength() < 5) return;
        moved_ = true;
        if (ease_) ease_->stop();
        cameraMoved_ = true;
        camera_.orbit(static_cast<float>(-by.x()) * 0.35f, static_cast<float>(by.y()) * 0.25f);
        pointer_ = at;
        hovered_ = -1;
        changed();
        return;
    }
    pointer_ = at;
    setHovered(partAt(at));
    setCursor(hovered_ >= 0 || overlay_->markAt(at) >= 0 ? Qt::PointingHandCursor : Qt::ArrowCursor);
}

void PcView::mouseReleaseEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton || !dragging_) return;
    dragging_ = false;
    if (!moved_) {
        if (const int marked = overlay_->markAt(event->position()); marked >= 0 && marked < static_cast<int>(scene_.parts.size())) {
            emit markChosen(text(scene_.parts[static_cast<std::size_t>(marked)].id));
            return;
        }
        selected_ = partAt(event->position());
        emit partChosen(selectedPart());
    }
    changed();
}

void PcView::mouseDoubleClickEvent(QMouseEvent*) { resetCamera(); }

void PcView::wheelEvent(QWheelEvent* event) {
    const int steps = event->angleDelta().y();
    if (!steps) return event->ignore();
    if (ease_) ease_->stop();
    cameraMoved_ = true;
    camera_.zoom(steps > 0 ? 0.9f : 1.1f, fitDistance_);
    changed();
    event->accept();
}

void PcView::leaveEvent(QEvent*) { setHovered(-1); }

void PcView::keyPressEvent(QKeyEvent* event) {
    const auto turn = [this](float yaw, float pitch) {
        cameraMoved_ = true;
        camera_.orbit(yaw, pitch);
        changed();
    };
    const auto zoom = [this](float factor) {
        cameraMoved_ = true;
        camera_.zoom(factor, fitDistance_);
        changed();
    };
    switch (event->key()) {
        case Qt::Key_Left: turn(8, 0); break;
        case Qt::Key_Right: turn(-8, 0); break;
        case Qt::Key_Up: turn(0, 5); break;
        case Qt::Key_Down: turn(0, -5); break;
        case Qt::Key_Plus:
        case Qt::Key_Equal: zoom(0.9f); break;
        case Qt::Key_Minus: zoom(1.1f); break;
        case Qt::Key_Home: resetCamera(); break;
        case Qt::Key_Return:
        case Qt::Key_Enter:
        case Qt::Key_Space:
            if (hovered_ >= 0) {
                selected_ = hovered_;
                emit partChosen(selectedPart());
                changed();
            }
            break;
        default: QRhiWidget::keyPressEvent(event);
    }
}

bool PcView::focusNextPrevChild(bool next) {
    // Tab walks the parts, then leaves the drawing.
    const int count = static_cast<int>(scene_.parts.size());
    const int at = hovered_ < 0 ? (next ? 0 : count - 1) : hovered_ + (next ? 1 : -1);
    if (!hasFocus() || broken_ || at < 0 || at >= count) {
        setHovered(-1);
        return QRhiWidget::focusNextPrevChild(next);
    }
    pointer_ = {};
    setHovered(at);
    QAccessibleEvent walked(this, QAccessible::Focus);
    walked.setChild(at);
    QAccessible::updateAccessibility(&walked);
    Camera goal = camera_;
    const Vec3 middle = scene_.bounds.center();
    goal.target = middle + (scene_.parts[static_cast<std::size_t>(at)].box.center() - middle) * 0.5f;
    goal.distance = fitDistance_ * 0.8f;
    cameraMoved_ = true;
    easeTo(goal);
    return true;
}

void PcView::focusInEvent(QFocusEvent* event) {
    QRhiWidget::focusInEvent(event);
    changed();
}

void PcView::focusOutEvent(QFocusEvent* event) {
    QRhiWidget::focusOutEvent(event);
    if (!underMouse()) setHovered(-1);
}

}  // namespace ludoris::desktop::pc3d
