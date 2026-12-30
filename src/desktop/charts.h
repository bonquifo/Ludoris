#pragma once
// The hand-drawn charts of the catalogue. They draw exactly what the view models hold; a missing reading is a gap.
#include "application/report.h"

#include <QWidget>

#include <optional>
#include <vector>

namespace ludoris::desktop {

// Frame time over the whole recording, with the target line and a mark on every stall.
class FrameChart : public QWidget {
    Q_OBJECT
public:
    FrameChart(std::vector<application::ChartBucket> buckets, std::vector<application::Spike> spikes,
               std::optional<double> targetFps, double seconds, QWidget* parent = nullptr);
    QSize minimumSizeHint() const override { return {320, 220}; }

signals:
    void picked(double seconds);   // a moment was clicked, or Enter pressed (the longest stall)

protected:
    void paintEvent(QPaintEvent*) override;
    void mousePressEvent(QMouseEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;

private:
    std::vector<application::ChartBucket> buckets_;
    std::vector<application::Spike> spikes_;
    std::optional<double> targetFps_;
    double seconds_;
};

// Synchronized tracks over one window of time. Click selects a moment; wheel zooms; the arrow keys move.
class TrackChart : public QWidget {
    Q_OBJECT
public:
    explicit TrackChart(application::TraceView view, QWidget* parent = nullptr);
    QSize minimumSizeHint() const override { return {420, 440}; }

signals:
    void picked(double seconds);
    void zoomed(double factor);
    void moved(double fraction);        // of the window, negative is earlier
    void stallRequested(int direction); // the previous (-1) or next (+1) stall

protected:
    void paintEvent(QPaintEvent*) override;
    void mousePressEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;

private:
    QRectF plot() const;

    application::TraceView view_;
};

// Average and 1% low of each recording of a game, oldest on the left, with a mark before a recording where something
// changed (settings, driver, build). Recordings without figures leave a gap.
class TrendChart : public QWidget {
    Q_OBJECT
public:
    struct Point {
        std::optional<double> avgFps, lowFps;
        bool changed = false;
        QString detail;            // for the tooltip: when, figures and what changed
    };
    explicit TrendChart(std::vector<Point> points, QWidget* parent = nullptr);
    QSize minimumSizeHint() const override { return {320, 170}; }

signals:
    void picked(int index);   // a recording's point was clicked

protected:
    void paintEvent(QPaintEvent*) override;
    bool event(QEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;

private:
    double xOf(std::size_t index) const;

    std::vector<Point> points_;
};

// One horizontal bar on a shared scale: a measured value fills from zero, a range covers only its span.
class RangeBar : public QWidget {
    Q_OBJECT
public:
    RangeBar(double minimum, double maximum, QWidget* parent = nullptr);
    void setValue(double value, const QColor& color);
    void setRange(double low, double high, const QColor& color);
    void setTarget(std::optional<double> target, bool label);
    void setTicks(bool show) { ticks_ = show; updateGeometry(); }
    QSize sizeHint() const override { return {260, (ticks_ ? 40 : 12) + (targetLabel_ ? 22 : 0)}; }
    QSize minimumSizeHint() const override { return {120, sizeHint().height()}; }

protected:
    void paintEvent(QPaintEvent*) override;

private:
    double minimum_, maximum_;
    std::optional<double> low_, high_, target_;
    QColor color_;
    bool targetLabel_ = false;
    bool ticks_ = false;
};

}  // namespace ludoris::desktop
