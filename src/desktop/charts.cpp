#include "charts.h"

#include "application/format.h"
#include "page.h"
#include "theme.h"

#include <QHelpEvent>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QToolTip>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>

namespace ludoris::desktop {

namespace {

// A round number at or above `value`, for the top of an axis.
double ceiling(double value) {
    for (const double step : {16.7, 33.3, 50.0, 66.7, 100.0, 150.0, 200.0, 300.0, 500.0})
        if (value <= step) return step;
    return std::ceil(value / 100.0) * 100.0;
}

}  // namespace

TrendChart::TrendChart(std::vector<Point> points, QWidget* parent) : QWidget(parent), points_(std::move(points)) {
    setAccessibleName(tr("Trend over the recordings"));
    QStringList lines;
    for (const auto& p : points_) lines << p.detail;
    setAccessibleDescription(lines.join(QStringLiteral("; ")));
}

double TrendChart::xOf(std::size_t index) const {
    const double left = 46, right = width() - 18;
    if (points_.size() < 2) return (left + right) / 2;
    return left + 10 + (right - left - 20) * static_cast<double>(index) / static_cast<double>(points_.size() - 1);
}

void TrendChart::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF plot = QRectF(rect()).adjusted(46, 8, -18, -26);
    double highest = 0;
    for (const auto& point : points_) highest = std::max({highest, point.avgFps.value_or(0), point.lowFps.value_or(0)});
    if (highest <= 0) {
        p.setPen(theme::kSecondary);
        p.drawText(rect(), Qt::AlignCenter, tr("No figures yet."));
        return;
    }
    const double top = std::ceil(highest * 1.15 / 10.0) * 10.0;
    const auto y = [&](double fps) { return plot.bottom() - plot.height() * std::clamp(fps / top, 0.0, 1.0); };
    p.setFont(theme::font(12));
    for (int i = 0; i <= 2; ++i) {
        const double value = top * i / 2;
        p.setPen(QPen(QColor(0x30, 0x35, 0x39), 1));
        p.drawLine(QPointF(plot.left(), y(value)), QPointF(plot.right(), y(value)));
        p.setPen(theme::kSecondary);
        p.drawText(QRectF(0, y(value) - 9, 40, 18), Qt::AlignRight | Qt::AlignVCenter, QString::number(value, 'f', 0));
    }
    for (std::size_t i = 1; i < points_.size(); ++i) {
        if (!points_[i].changed) continue;
        const double x = (xOf(i - 1) + xOf(i)) / 2;
        p.setPen(QPen(theme::kOrange, 1, Qt::DashLine));
        p.drawLine(QPointF(x, plot.top()), QPointF(x, plot.bottom()));
    }
    const auto series = [&](const QColor& color, const auto& value) {
        std::optional<QPointF> last;
        for (std::size_t i = 0; i < points_.size(); ++i) {
            const std::optional<double> v = value(points_[i]);
            if (!v) {
                last.reset();
                continue;
            }
            const QPointF at(xOf(i), y(*v));
            p.setPen(QPen(color, 2));
            if (last) p.drawLine(*last, at);
            p.setBrush(color);
            p.drawEllipse(at, 3.5, 3.5);
            last = at;
        }
    };
    series(theme::kLime, [](const Point& point) { return point.avgFps; });
    series(theme::kBlue, [](const Point& point) { return point.lowFps; });
    p.setPen(theme::kLime);
    p.drawText(QRectF(plot.left(), plot.bottom() + 6, 90, 18), Qt::AlignLeft, tr("Average FPS"));
    p.setPen(theme::kBlue);
    p.drawText(QRectF(plot.left() + 104, plot.bottom() + 6, 80, 18), Qt::AlignLeft, tr("1% low"));
    p.setPen(theme::kOrange);
    p.drawText(QRectF(plot.left() + 190, plot.bottom() + 6, 200, 18), Qt::AlignLeft, tr("Dashed: something changed"));
}

void TrendChart::mousePressEvent(QMouseEvent* event) {
    for (std::size_t i = 0; i < points_.size(); ++i)
        if (std::fabs(xOf(i) - event->position().x()) < 14) return emit picked(static_cast<int>(i));
}

bool TrendChart::event(QEvent* event) {
    if (event->type() == QEvent::ToolTip) {
        const auto* help = static_cast<QHelpEvent*>(event);
        std::optional<std::size_t> nearest;
        for (std::size_t i = 0; i < points_.size(); ++i)
            if (std::fabs(xOf(i) - help->pos().x()) < 14 &&
                (!nearest || std::fabs(xOf(i) - help->pos().x()) < std::fabs(xOf(*nearest) - help->pos().x())))
                nearest = i;
        if (nearest) QToolTip::showText(help->globalPos(), points_[*nearest].detail, this);
        else QToolTip::hideText();
        return true;
    }
    return QWidget::event(event);
}

FrameChart::FrameChart(std::vector<application::ChartBucket> buckets, std::vector<application::Spike> spikes,
                       std::optional<double> targetFps, double seconds, QWidget* parent)
    : QWidget(parent), buckets_(std::move(buckets)), spikes_(std::move(spikes)), targetFps_(targetFps), seconds_(seconds) {
    setAccessibleName(tr("Frame time chart"));
    QString summary = tr("%n stall(s) marked.", nullptr, static_cast<int>(spikes_.size()));
    if (targetFps_) summary += " " + tr("Target %1 milliseconds.").arg(1000.0 / *targetFps_, 0, 'f', 1);
    setAccessibleDescription(summary);
    setCursor(Qt::PointingHandCursor);
    setFocusPolicy(Qt::TabFocus);
    setToolTip(tr("Click a moment to inspect it in the timeline (Enter opens the longest stall)."));
}

void FrameChart::mousePressEvent(QMouseEvent* event) {
    const double width = this->width() - 46 - 18;   // the plot's margins, as painted
    if (event->button() != Qt::LeftButton || width <= 0 || seconds_ <= 0 || buckets_.empty()) return;
    emit picked(seconds_ * std::clamp((event->position().x() - 46) / width, 0.0, 1.0));
}

void FrameChart::keyPressEvent(QKeyEvent* event) {
    if ((event->key() != Qt::Key_Return && event->key() != Qt::Key_Enter && event->key() != Qt::Key_Space) || buckets_.empty()) {
        QWidget::keyPressEvent(event);
        return;
    }
    const auto longest = std::max_element(spikes_.begin(), spikes_.end(), [](const auto& a, const auto& b) { return a.ms < b.ms; });
    emit picked(longest != spikes_.end() ? longest->seconds : seconds_ / 2);
}

void FrameChart::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF plot = QRectF(rect()).adjusted(46, 10, -18, -26);
    if (hasFocus()) {
        p.setPen(QPen(theme::kLime, 2));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(QRectF(rect()).adjusted(1, 1, -1, -1), 6, 6);
    }
    if (buckets_.empty() || seconds_ <= 0) {
        p.setPen(theme::kSecondary);
        p.drawText(rect(), Qt::AlignCenter, tr("No frames were recorded."));
        return;
    }
    double highest = 0;
    for (const auto& b : buckets_)
        if (b.meanMs) highest = std::max(highest, *b.meanMs);
    for (const auto& s : spikes_) highest = std::max(highest, s.ms);
    if (targetFps_) highest = std::max(highest, 1000.0 / *targetFps_);
    const double top = ceiling(highest * 1.05);
    const auto x = [&](double seconds) { return plot.left() + plot.width() * std::clamp(seconds / seconds_, 0.0, 1.0); };
    const auto y = [&](double ms) { return plot.bottom() - plot.height() * std::clamp(ms / top, 0.0, 1.0); };

    p.setFont(theme::font(12));
    for (int i = 0; i <= 3; ++i) {
        const double value = top * i / 3;
        p.setPen(QPen(theme::kLine, 1));
        p.drawLine(QPointF(plot.left(), y(value)), QPointF(plot.right(), y(value)));
        p.setPen(theme::kSecondary);
        p.drawText(QRectF(0, y(value) - 8, plot.left() - 10, 16), Qt::AlignRight | Qt::AlignVCenter,
                   qs(application::number(value, value < 100 && i ? 1 : 0)));
    }
    for (int i = 0; i <= 6; ++i) {
        const double seconds = seconds_ * i / 6;
        const double px = x(seconds);
        p.drawText(QRectF(px - 30, plot.bottom() + 6, 60, 16), Qt::AlignCenter, qs(application::clock(seconds)));
    }

    // The typical frame of each bucket; a bucket without frames breaks the line.
    QPainterPath line, fill;
    bool drawing = false;
    double lastX = 0;
    for (const auto& b : buckets_) {
        if (!b.meanMs) {
            if (drawing) fill.lineTo(lastX, plot.bottom());
            drawing = false;
            continue;
        }
        const QPointF point(x(b.seconds), y(*b.meanMs));
        if (!drawing) {
            line.moveTo(point);
            fill.moveTo(point.x(), plot.bottom());
            fill.lineTo(point);
            drawing = true;
        } else {
            line.lineTo(point);
            fill.lineTo(point);
        }
        lastX = point.x();
    }
    if (drawing) fill.lineTo(lastX, plot.bottom());
    QColor shade = theme::kLime;
    shade.setAlpha(24);
    p.fillPath(fill, shade);
    p.setPen(QPen(theme::kLime, 1.6));
    p.drawPath(line);

    if (targetFps_) {
        p.setPen(QPen(QColor(0x9a, 0xa4, 0xad), 1, Qt::DashLine));
        p.drawLine(QPointF(plot.left(), y(1000.0 / *targetFps_)), QPointF(plot.right(), y(1000.0 / *targetFps_)));
    }
    for (const auto& s : spikes_) {
        const QPointF at(x(s.seconds), y(s.ms));
        p.setPen(QPen(theme::kLime, 1.4));
        p.drawLine(QPointF(at.x(), plot.bottom()), at);
        p.setPen(Qt::NoPen);
        p.setBrush(theme::kOrange);
        p.drawEllipse(at, 4.5, 4.5);
    }
}

TrackChart::TrackChart(application::TraceView view, QWidget* parent) : QWidget(parent), view_(std::move(view)) {
    setFocusPolicy(Qt::StrongFocus);
    setCursor(Qt::CrossCursor);
    setAccessibleName(tr("Synchronized tracks"));
    QStringList spoken;
    for (const auto& t : view_.tracks) spoken << qs(t.name) + " " + (t.available ? qs(t.value) : qs(t.note));
    setAccessibleDescription(spoken.join(". ") + ". " +
                             tr("Left and right move in time, plus and minus zoom, page up and page down go to the previous or "
                                "next stall."));
}

QRectF TrackChart::plot() const { return QRectF(rect()).adjusted(11, 0, -16, -30); }

void TrackChart::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF area = plot();
    const double span = view_.toSeconds - view_.fromSeconds;
    if (span <= 0 || view_.tracks.empty()) return;
    const auto x = [&](double seconds) { return area.left() + area.width() * std::clamp((seconds - view_.fromSeconds) / span, 0.0, 1.0); };

    if (view_.selectedSeconds && *view_.selectedSeconds >= view_.fromSeconds && *view_.selectedSeconds <= view_.toSeconds) {
        const double at = x(*view_.selectedSeconds);
        const double half = std::max(6.0, area.width() * 0.028);
        QColor band = theme::kOrange;
        band.setAlpha(22);
        p.fillRect(QRectF(at - half, area.top() + 4, half * 2, area.height() - 4), band);
        p.setPen(QPen(theme::kOrange, 1, Qt::DashLine));
        p.drawLine(QPointF(at, area.top()), QPointF(at, area.bottom()));
    }

    const QColor colors[] = {theme::kLime, theme::kBlue, theme::kViolet, theme::kOrange};
    const double height = area.height() / static_cast<double>(view_.tracks.size());
    double frameTop = 0;   // frame time and GPU busy share a scale, so a drop in GPU work is comparable
    for (const auto& [t, ms] : view_.tracks.front().points) frameTop = std::max(frameTop, ms);
    for (std::size_t i = 0; i < view_.tracks.size(); ++i) {
        const auto& track = view_.tracks[i];
        const double top = area.top() + height * static_cast<double>(i);
        const QRectF header(area.left(), top + 8, area.width(), 20);
        p.setFont(theme::font(14));
        p.setPen(theme::kText);
        p.drawText(header, Qt::AlignLeft | Qt::AlignVCenter, qs(track.name));
        p.setPen(theme::kSecondary);
        p.drawText(header, Qt::AlignRight | Qt::AlignVCenter, track.available ? qs(track.value) : qs(track.note));
        p.setPen(QPen(theme::kLine, 1));
        p.drawLine(QPointF(area.left(), top + height - 1), QPointF(area.right(), top + height - 1));
        if (!track.available) continue;

        double highest = i < 2 ? frameTop : 0;
        if (i >= 2)
            for (const auto& [t, value] : track.points) highest = std::max(highest, value);
        if (highest <= 0) highest = 1;
        const double base = top + height - 10, room = height - 44;
        QPainterPath path;
        bool first = true;
        for (const auto& [t, value] : track.points) {
            const QPointF point(x(t), base - room * std::clamp(value / highest, 0.0, 1.0));
            if (first) path.moveTo(point);
            else path.lineTo(point);
            first = false;
        }
        p.setPen(QPen(colors[i % 4], 1.6));
        p.drawPath(path);
        if (track.points.size() < 12) {
            p.setBrush(colors[i % 4]);
            for (const auto& [t, value] : track.points)
                p.drawEllipse(QPointF(x(t), base - room * std::clamp(value / highest, 0.0, 1.0)), 3, 3);
            p.setBrush(Qt::NoBrush);
        }
    }

    p.setFont(theme::font(13));
    for (int i = 0; i <= 4; ++i) {
        const double seconds = view_.fromSeconds + span * i / 4;
        const double px = area.left() + area.width() * i / 4;
        p.setPen(theme::kSecondary);
        const QRectF label(std::clamp(px - 40, 0.0, width() - 80.0), area.bottom() + 8, 80, 18);
        p.drawText(label, Qt::AlignCenter, qs(application::clock(seconds)) + (span < 8 ? QStringLiteral(".%1").arg(
                   static_cast<int>((seconds - std::floor(seconds)) * 10)) : QString()));
    }
    if (hasFocus()) {
        p.setPen(QPen(theme::kLime, 2));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(QRectF(rect()).adjusted(1, 1, -1, -1), 6, 6);
    }
}

void TrackChart::mousePressEvent(QMouseEvent* event) {
    const QRectF area = plot();
    const double fraction = std::clamp((event->position().x() - area.left()) / area.width(), 0.0, 1.0);
    emit picked(view_.fromSeconds + fraction * (view_.toSeconds - view_.fromSeconds));
}

void TrackChart::wheelEvent(QWheelEvent* event) {
    if (event->angleDelta().y() != 0) emit zoomed(event->angleDelta().y() > 0 ? 0.5 : 2.0);
    event->accept();
}

void TrackChart::keyPressEvent(QKeyEvent* event) {
    switch (event->key()) {
        case Qt::Key_Left: emit moved(-0.25); return;
        case Qt::Key_Right: emit moved(0.25); return;
        case Qt::Key_Plus:
        case Qt::Key_Equal: emit zoomed(0.5); return;
        case Qt::Key_Minus: emit zoomed(2.0); return;
        case Qt::Key_PageUp: emit stallRequested(-1); return;
        case Qt::Key_PageDown: emit stallRequested(1); return;
        default: QWidget::keyPressEvent(event);
    }
}

RangeBar::RangeBar(double minimum, double maximum, QWidget* parent)
    : QWidget(parent), minimum_(minimum), maximum_(std::max(maximum, minimum + 1)) {
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
}

void RangeBar::setValue(double value, const QColor& color) {
    low_ = minimum_;
    high_ = value;
    color_ = color;
}

void RangeBar::setRange(double low, double high, const QColor& color) {
    low_ = low;
    high_ = high;
    color_ = color;
}

void RangeBar::setTarget(std::optional<double> target, bool label) {
    target_ = target;
    targetLabel_ = label && target.has_value();
    updateGeometry();
}

void RangeBar::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const double top = targetLabel_ ? 22 : 0;
    const QRectF track(0, top + 1, width(), 10);
    const auto x = [&](double v) { return track.width() * std::clamp((v - minimum_) / (maximum_ - minimum_), 0.0, 1.0); };
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(0x35, 0x3b, 0x40));
    if (!ticks_ || low_) p.drawRoundedRect(track, 5, 5);   // without a value this is only an axis
    if (low_ && high_) {
        double left = x(*low_), right = x(*high_);
        if (right - left < 8) {   // a single value is still visible
            left = std::max(0.0, right - 8);
            right = left + 8;
        }
        p.setBrush(color_);
        p.drawRoundedRect(QRectF(left, track.top(), right - left, track.height()), 5, 5);
    }
    if (target_) {
        const double at = x(*target_);
        p.setPen(QPen(targetLabel_ ? theme::kLime : QColor(0x9a, 0xa4, 0xad), targetLabel_ ? 2 : 1,
                      targetLabel_ ? Qt::SolidLine : Qt::DashLine));
        p.drawLine(QPointF(at, targetLabel_ ? top - 4 : 0), QPointF(at, track.bottom() + (targetLabel_ ? 5 : 1)));
        if (targetLabel_) {
            p.setFont(theme::font(13));
            const QString text = tr("%1 FPS target").arg(qs(application::number(*target_, 0)));
            const double w = p.fontMetrics().horizontalAdvance(text) + 4;
            p.drawText(QRectF(std::clamp(at - w / 2, 0.0, width() - w), 0, w, 16), Qt::AlignCenter, text);
        }
    }
    if (ticks_) {
        p.setPen(theme::kSecondary);
        p.setFont(theme::font(13));
        for (int i = 0; i <= 5; ++i) {
            const double value = minimum_ + (maximum_ - minimum_) * i / 5;
            const QRectF label(std::clamp(x(value) - 30, 0.0, width() - 60.0), track.bottom() + 8, 60, 18);
            p.drawText(label, (i == 0 ? Qt::AlignLeft : i == 5 ? Qt::AlignRight : Qt::AlignHCenter) | Qt::AlignVCenter,
                       qs(application::number(value, 0)));
        }
    }
}

}  // namespace ludoris::desktop
