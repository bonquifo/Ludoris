#include "library_delegates.h"

#include "application/format.h"
#include "library_model.h"
#include "theme.h"

#include <QFileInfo>
#include <QImageReader>
#include <QPainter>
#include <QPainterPath>
#include <QPixmapCache>

namespace ludoris::desktop {

namespace {

QString text(const std::string& s) { return QString::fromStdString(s); }

// Decoded once per file version and target size; the cache is bounded by QPixmapCache's limit.
QPixmap artwork(const QString& path, const QSize& pixels) {
    const QFileInfo file(path);
    if (!file.isFile()) return {};
    const QString key = QStringLiteral("cover:%1:%2:%3x%4")
                            .arg(path).arg(file.lastModified().toMSecsSinceEpoch()).arg(pixels.width()).arg(pixels.height());
    QPixmap cached;
    if (QPixmapCache::find(key, &cached)) return cached;
    QImageReader reader(path);
    reader.setAutoTransform(true);
    const QSize source = reader.size();
    if (!source.isValid() || source.width() > 16384 || source.height() > 16384) return {};
    reader.setScaledSize(source.scaled(pixels, Qt::KeepAspectRatioByExpanding));
    const QImage image = reader.read();
    if (image.isNull()) return {};
    cached = QPixmap::fromImage(image.copy((image.width() - pixels.width()) / 2, (image.height() - pixels.height()) / 2,
                                           pixels.width(), pixels.height()));
    QPixmapCache::insert(key, cached);
    return cached;
}

void drawText(QPainter& p, const QRectF& rect, const QString& value, const QFont& font, const QColor& color,
              int flags = Qt::AlignLeft | Qt::AlignVCenter) {
    p.setFont(font);
    p.setPen(color);
    p.drawText(rect, flags, QFontMetricsF(font).elidedText(value, Qt::ElideRight, rect.width()));
}

void drawChevron(QPainter& p, const QPointF& center, const QColor& color) {
    theme::icon("forward", color).paint(&p, QRectF(center.x() - 8.5, center.y() - 8.5, 17, 17).toRect());
}

void drawStatus(QPainter& p, const QRectF& rect, application::CardStatus status) {
    const QColor color = statusColor(status);
    p.setPen(Qt::NoPen);
    p.setBrush(color);
    p.drawEllipse(QRectF(rect.left(), rect.center().y() - 4, 8, 8));
    drawText(p, rect.adjusted(16, 0, 0, 0), QString::fromLatin1(application::statusText(status)),
             theme::font(15, QFont::Medium), status == application::CardStatus::Added ? QColor(0xcc, 0xd4, 0xdb) : color);
}

}  // namespace

QColor statusColor(application::CardStatus status) {
    switch (status) {
        case application::CardStatus::ReportReady: return theme::kLime;
        case application::CardStatus::Inspected: return theme::kBlue;
        case application::CardStatus::Missing: return theme::kOrange;
        case application::CardStatus::Added:
        case application::CardStatus::Archived: break;
    }
    return theme::kSecondary;
}

void paintCover(QPainter& painter, const QRectF& rect, const application::GameCard& game, double radius, bool roundBottom) {
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    QPainterPath clip;
    clip.addRoundedRect(rect, radius, radius);
    if (!roundBottom) {
        QPainterPath bottom;
        bottom.addRect(QRectF(rect.left(), rect.bottom() - radius, rect.width(), radius));
        clip = clip.united(bottom);
    }
    painter.setClipPath(clip, Qt::IntersectClip);
    const qreal ratio = painter.device()->devicePixelRatioF();
    const QPixmap picture = game.artworkPath.empty() ? QPixmap() : artwork(text(game.artworkPath), (rect.size() * ratio).toSize());
    if (!picture.isNull()) {
        painter.drawPixmap(rect, picture, QRectF(picture.rect()));
    } else {
        QLinearGradient shade(rect.topLeft(), rect.bottomRight());
        shade.setColorAt(0, QColor(0x2a, 0x31, 0x36));
        shade.setColorAt(1, QColor(0x1b, 0x20, 0x23));
        painter.fillRect(rect, shade);
        const int size = static_cast<int>(std::min(rect.width(), rect.height()) * 0.34);
        drawText(painter, rect, text(game.initials), theme::font(std::max(size, 14), QFont::DemiBold), QColor(0x8f, 0x9a, 0xa2),
                 Qt::AlignCenter);
    }
    painter.restore();
}

void CardDelegate::paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const {
    const auto* game = model_.card(index);
    if (!game) return;
    QPainter& p = *painter;
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF card(option.rect.left() + 0.5, option.rect.top() + 0.5, width_ - 1, kCardHeight - 1);
    const bool hovered = option.state & QStyle::State_MouseOver;
    const bool selected = option.state & QStyle::State_Selected;
    const bool focused = option.state & QStyle::State_HasFocus;

    p.setPen(Qt::NoPen);
    p.setBrush(hovered ? QColor(0x21, 0x27, 0x2a) : QColor(0x19, 0x1e, 0x21));
    p.drawRoundedRect(card, 11, 11);
    const QRectF cover(card.left(), card.top(), card.width(), 287);
    paintCover(p, cover, *game, 11, false);

    const double left = card.left() + 17, right = card.right() - 17, width = right - left;
    double y = cover.bottom() + 17;
    drawText(p, {left, y, width - 22, 24}, text(game->name), theme::font(18, QFont::DemiBold, -0.3), theme::kText);
    drawChevron(p, {right - 6, y + 12}, hovered ? theme::kLime : QColor(0x9a, 0xa5, 0xac));
    y += 28;
    theme::icon("games", theme::kSecondary).paint(&p, QRectF(left, y + 3, 14, 14).toRect());
    drawText(p, {left + 20, y, width - 20, 20}, text(game->launcherText), theme::font(14), theme::kSecondary);
    y += 26;
    const QString when = game->latest ? text(game->latest->when + application::kDot + game->latest->length)
                                      : QObject::tr("No captures");
    drawText(p, {left, y, width, 20}, when, theme::font(14), QColor(0xad, 0xb6, 0xbc));
    y += 36;
    p.setPen(QPen(QColor(0x33, 0x3a, 0x3e), 1));
    p.drawLine(QPointF(left, y), QPointF(right, y));
    y += 14;
    if (game->latest) {
        const double half = width / 2;
        const std::pair<QString, std::optional<double>> cells[] = {{QObject::tr("Avg FPS"), game->avgFps},
                                                                   {QObject::tr("1% low"), game->onePercentLowFps}};
        for (int i = 0; i < 2; ++i) {
            const double x = left + i * half + (i ? 18 : 0);
            drawText(p, {x, y + 4, half - 20, 20}, cells[i].first, theme::font(14), theme::kSecondary);
            drawText(p, {x, y + 30, half - 20, 28}, text(application::number(cells[i].second)),
                     theme::font(22, QFont::DemiBold, -0.4), theme::kText);
            if (i == 0 && game->shownFps)
                drawText(p, {x, y + 56, half - 20, 16}, QObject::tr("%1 shown").arg(text(application::number(game->shownFps))),
                         theme::font(12), theme::kSecondary);
        }
        p.setPen(QPen(QColor(0x34, 0x3a, 0x40), 1));
        p.drawLine(QPointF(left + half, y), QPointF(left + half, y + 62));
    } else {
        drawStatus(p, {left, y + 16, width, 30}, game->status);
    }

    p.setBrush(Qt::NoBrush);
    if (focused) p.setPen(QPen(theme::kLime, 2));
    else if (hovered || selected) p.setPen(QPen(QColor(0x86, 0x9a, 0x79), 1));
    else p.setPen(QPen(QColor(0x35, 0x3b, 0x40), 1));
    p.drawRoundedRect(focused ? card.adjusted(0.5, 0.5, -0.5, -0.5) : card, 11, 11);
    p.restore();
}

void RowDelegate::paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const {
    const auto* game = model_.card(index);
    if (!game) return;
    QPainter& p = *painter;
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF cell = option.rect;
    const bool active = index.row() == hovered_ || (option.state & QStyle::State_Selected);
    p.fillRect(cell, active ? QColor(0x21, 0x27, 0x2a) : theme::kPanel);
    p.setPen(QPen(QColor(0x31, 0x38, 0x3d), 1));
    p.drawLine(cell.topLeft(), cell.topRight());

    const double middle = cell.center().y();
    const double left = cell.left() + (index.column() == LibraryModel::Game ? 24 : 12);
    const double width = cell.right() - left - 4;
    switch (index.column()) {
        case LibraryModel::Game: {
            paintCover(p, {left, middle - 31, 81, 62}, *game, 6);
            const double x = left + 96;
            const double textWidth = cell.right() - x - 4;
            drawText(p, {x, middle - 24, textWidth, 24}, text(game->name), theme::font(17, QFont::DemiBold, -0.3), theme::kText);
            std::string subline = game->latest && !game->latest->settings.empty() ? game->latest->settings : game->executable;
            if (subline.empty()) subline = QObject::tr("Path not saved").toStdString();
            subline = game->launcherText + application::kDot + subline;
            drawText(p, {x, middle + 4, textWidth, 20}, text(subline), theme::font(14), theme::kSecondary);
            break;
        }
        case LibraryModel::LastCapture:
            if (game->latest) {
                drawText(p, {left, middle - 22, width, 22}, text(game->latest->when), theme::font(15), theme::kText);
                drawText(p, {left, middle + 2, width, 20}, text(game->latest->length), theme::font(14), theme::kSecondary);
            } else {
                drawText(p, {left, middle - 11, width, 22}, QObject::tr("No captures"), theme::font(15), theme::kText);
            }
            break;
        case LibraryModel::AvgFps:
        case LibraryModel::OnePercentLow:
            drawText(p, {left, middle - 14, width, 28},
                     text(application::number(index.column() == LibraryModel::AvgFps ? game->avgFps : game->onePercentLowFps)),
                     theme::font(18, QFont::DemiBold), theme::kText);
            if (index.column() == LibraryModel::AvgFps && game->shownFps)
                drawText(p, {left, middle + 12, width, 18}, QObject::tr("%1 shown").arg(text(application::number(game->shownFps))),
                         theme::font(13), theme::kSecondary);
            break;
        case LibraryModel::Status:
            drawStatus(p, {left, middle - 15, width, 30}, game->status);
            break;
        case LibraryModel::Open:
            drawChevron(p, {cell.center().x() - 6, middle}, active ? theme::kLime : QColor(0x9a, 0xa5, 0xac));
            break;
        default: break;
    }
    // The focused row is outlined across all of its cells.
    if ((option.state & QStyle::State_Selected) && option.widget && option.widget->hasFocus()) {
        p.setPen(QPen(theme::kLime, 2));
        p.drawLine(QPointF(cell.left(), cell.top() + 1), QPointF(cell.right() + 1, cell.top() + 1));
        p.drawLine(QPointF(cell.left(), cell.bottom()), QPointF(cell.right() + 1, cell.bottom()));
    }
    p.restore();
}

}  // namespace ludoris::desktop
