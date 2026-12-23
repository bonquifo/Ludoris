#include "library_model.h"

#include "application/format.h"

namespace ludoris::desktop {

void LibraryModel::setGames(std::vector<application::GameCard> games) {
    beginResetModel();
    games_ = std::move(games);
    endResetModel();
}

const application::GameCard* LibraryModel::card(const QModelIndex& index) const {
    if (!index.isValid() || index.row() < 0 || index.row() >= static_cast<int>(games_.size())) return nullptr;
    return &games_[static_cast<std::size_t>(index.row())];
}

int LibraryModel::rowOf(const GameId& id) const {
    for (std::size_t i = 0; i < games_.size(); ++i)
        if (games_[i].id == id) return static_cast<int>(i);
    return -1;
}

QVariant LibraryModel::data(const QModelIndex& index, int role) const {
    const auto* game = card(index);
    if (!game) return {};
    const auto text = [](const std::string& s) { return QString::fromStdString(s); };
    const QString lastCapture = game->latest ? text(game->latest->when + ", " + game->latest->length) : tr("No captures");
    if (role == Qt::DisplayRole) {
        switch (index.column()) {
            case Game: return text(game->name);
            case LastCapture: return lastCapture;
            case AvgFps: return text(application::number(game->avgFps));
            case OnePercentLow: return text(application::number(game->onePercentLowFps));
            case Status: return QString::fromLatin1(application::statusText(game->status));
            default: return {};
        }
    }
    // Screen readers hear the whole row, with missing numbers said as missing.
    if (role == Qt::AccessibleTextRole) {
        const auto spoken = [](std::optional<double> v) {
            return v ? QString::fromStdString(application::number(v)) : tr("not measured");
        };
        return tr("%1. %2. Last capture: %3. Average frames per second: %4. 1% low: %5.")
            .arg(text(game->name), QString::fromLatin1(application::statusText(game->status)), lastCapture,
                 spoken(game->avgFps), spoken(game->onePercentLowFps));
    }
    return {};
}

QVariant LibraryModel::headerData(int section, Qt::Orientation orientation, int role) const {
    if (orientation != Qt::Horizontal) return {};
    if (role == Qt::TextAlignmentRole) return QVariant::fromValue(Qt::AlignLeft | Qt::AlignVCenter);
    if (role != Qt::DisplayRole) return {};
    switch (section) {
        case Game: return tr("Game");
        case LastCapture: return tr("Last capture");
        case AvgFps: return tr("Avg FPS");
        case OnePercentLow: return tr("1% low");
        case Status: return tr("Status");
        default: return QString();
    }
}

}  // namespace ludoris::desktop
