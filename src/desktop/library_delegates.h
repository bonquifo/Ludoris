#pragma once
// Painting of the library's grid cards and list rows.
#include "application/library.h"

#include <QStyledItemDelegate>

namespace ludoris::desktop {

class LibraryModel;

// The player's artwork cropped to `rect`, or a tile with the game's initials when there is none.
void paintCover(QPainter& painter, const QRectF& rect, const application::GameCard& game, double radius,
                bool roundBottom = true);
QColor statusColor(application::CardStatus status);

class CardDelegate : public QStyledItemDelegate {
    Q_OBJECT
public:
    static constexpr int kCardHeight = 460;
    static constexpr int kGap = 18;

    CardDelegate(const LibraryModel& model, QObject* parent) : QStyledItemDelegate(parent), model_(model) {}
    // Width of one card; the view recomputes it so the columns fill the window.
    void setCardWidth(int width) { width_ = width; }
    void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override;
    QSize sizeHint(const QStyleOptionViewItem&, const QModelIndex&) const override {
        return {width_ + kGap, kCardHeight + kGap};
    }

private:
    const LibraryModel& model_;
    int width_ = 258;
};

class RowDelegate : public QStyledItemDelegate {
    Q_OBJECT
public:
    static constexpr int kRowHeight = 105;

    RowDelegate(const LibraryModel& model, QObject* parent) : QStyledItemDelegate(parent), model_(model) {}
    void setHoveredRow(int row) { hovered_ = row; }
    void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override;
    QSize sizeHint(const QStyleOptionViewItem&, const QModelIndex&) const override { return {100, kRowHeight}; }

private:
    const LibraryModel& model_;
    int hovered_ = -1;
};

}  // namespace ludoris::desktop
