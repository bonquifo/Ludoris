#pragma once
// One model for both library layouts: the grid shows column 0, the list shows every column, and they share a selection
// model, so switching layout keeps the same games and the same selected game.
#include "application/library.h"

#include <QAbstractTableModel>

#include <vector>

namespace ludoris::desktop {

class LibraryModel : public QAbstractTableModel {
    Q_OBJECT
public:
    enum Column { Game, LastCapture, AvgFps, OnePercentLow, Status, Open, ColumnCount };
    using QAbstractTableModel::QAbstractTableModel;

    void setGames(std::vector<application::GameCard> games);
    const application::GameCard* card(const QModelIndex& index) const;
    int rowOf(const GameId& id) const;   // -1 when not shown

    int rowCount(const QModelIndex& parent = {}) const override { return parent.isValid() ? 0 : static_cast<int>(games_.size()); }
    int columnCount(const QModelIndex& parent = {}) const override { return parent.isValid() ? 0 : ColumnCount; }
    QVariant data(const QModelIndex& index, int role) const override;
    QVariant headerData(int section, Qt::Orientation orientation, int role) const override;

private:
    std::vector<application::GameCard> games_;
};

}  // namespace ludoris::desktop
