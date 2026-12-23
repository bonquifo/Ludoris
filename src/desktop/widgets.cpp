#include "widgets.h"

#include "theme.h"

#include <QBoxLayout>
#include <QPainter>
#include <QStylePainter>

namespace ludoris::desktop {

QPushButton* makeButton(const QString& text, const QString& variant, const QString& icon) {
    // Qt leaves only a few pixels between an icon and its label; a leading space matches the catalogue.
    auto* button = new QPushButton(icon.isEmpty() || text.isEmpty() ? text : QStringLiteral(" ") + text);
    if (!variant.isEmpty()) button->setProperty("variant", variant);
    button->setCursor(Qt::PointingHandCursor);
    button->setAutoDefault(true);   // Enter activates the focused button
    if (!icon.isEmpty()) {
        const QColor color = variant == "primary" ? QColor(0x17, 0x20, 0x09) : variant == "link" ? theme::kLime : theme::kText;
        button->setIcon(theme::icon(icon, color));
        button->setIconSize({17, 17});
    }
    return button;
}

QLabel* makeLabel(const QString& text, const QString& role, bool wrap) {
    auto* label = new QLabel(text);
    if (!role.isEmpty()) label->setObjectName(role);
    label->setWordWrap(wrap);
    label->setTextFormat(Qt::PlainText);   // file names and titles are data, never markup
    return label;
}

QLabel* makeIcon(const QString& icon, const QColor& color, int size) {
    auto* label = new QLabel;
    label->setPixmap(theme::icon(icon, color).pixmap(QSize(size, size), label->devicePixelRatioF()));
    label->setFixedSize(size, size);
    return label;
}

QFrame* makePanel() {
    auto* frame = new QFrame;
    frame->setObjectName("panel");
    return frame;
}

QFrame* makeRule() {
    auto* frame = new QFrame;
    frame->setObjectName("rule");
    return frame;
}

QLabel* makeTag(const QString& text, const QString& tone) {
    auto* label = makeLabel(text, "tag");
    label->setProperty("tone", tone);
    label->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Maximum);
    return label;
}

void clearLayout(QBoxLayout* layout) {
    while (auto* item = layout->takeAt(0)) {
        if (auto* widget = item->widget()) {
            widget->hide();
            widget->deleteLater();
        }
        if (auto* child = dynamic_cast<QBoxLayout*>(item->layout())) clearLayout(child);
        delete item;
    }
}

ElidedLabel::ElidedLabel(const QString& text, const QString& role) : QLabel(text) {
    setObjectName(role);
    setTextFormat(Qt::PlainText);
    setToolTip(text);
}

void ElidedLabel::paintEvent(QPaintEvent*) {
    QStylePainter painter(this);
    painter.setPen(palette().color(foregroundRole()));
    painter.drawText(contentsRect(), Qt::AlignLeft | Qt::AlignVCenter,
                     fontMetrics().elidedText(text(), Qt::ElideRight, contentsRect().width()));
}

ToggleSwitch::ToggleSwitch(const QString& accessibleName, QWidget* parent) : QAbstractButton(parent) {
    setCheckable(true);
    setCursor(Qt::PointingHandCursor);
    setFocusPolicy(Qt::StrongFocus);
    setAccessibleName(accessibleName);
    setFixedSize(43, 26);
}

void ToggleSwitch::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF track(2, 2, 39, 22);
    p.setPen(Qt::NoPen);
    p.setBrush(isChecked() ? theme::kLime : QColor(0x46, 0x4e, 0x55));
    p.drawRoundedRect(track, 11, 11);
    p.setBrush(isChecked() ? QColor(0x1b, 0x24, 0x16) : QColor(0xe0, 0xe4, 0xe6));
    p.drawEllipse(QRectF(isChecked() ? track.right() - 18 : track.left() + 4, track.top() + 4, 14, 14));
    if (hasFocus()) {
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(theme::kLime, 2));
        p.drawRoundedRect(QRectF(1, 1, 41, 24), 12, 12);
    }
}

}  // namespace ludoris::desktop
