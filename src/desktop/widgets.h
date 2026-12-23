#pragma once
// Small building blocks shared by the screens.
#include <QAbstractButton>
#include <QFrame>
#include <QLabel>
#include <QPushButton>
#include <QString>

class QBoxLayout;

namespace ludoris::desktop {

// variant: "" (secondary), "primary", "link", "ghost". `icon` is a catalogue icon name or empty.
QPushButton* makeButton(const QString& text, const QString& variant = {}, const QString& icon = {});
// role is the style-sheet object name: "h1", "h2", "h3", "secondary", "note", "eyebrow", ...
QLabel* makeLabel(const QString& text, const QString& role = {}, bool wrap = false);
QLabel* makeIcon(const QString& icon, const QColor& color, int size = 19);
QFrame* makePanel();
QFrame* makeRule();
// A small status tag. tone: "" (neutral), "good" (lime) or "warn" (amber).
QLabel* makeTag(const QString& text, const QString& tone = {});
// Removes and deletes every item of a layout.
void clearLayout(QBoxLayout* layout);

// One line that ends in an ellipsis instead of being cut off; the full text is in the tooltip.
class ElidedLabel : public QLabel {
    Q_OBJECT
public:
    ElidedLabel(const QString& text, const QString& role);
    QSize minimumSizeHint() const override { return {40, QLabel::minimumSizeHint().height()}; }

protected:
    void paintEvent(QPaintEvent*) override;
};

// The 39 x 22 on/off switch of the catalogue. Keyboard operable like a check box.
class ToggleSwitch : public QAbstractButton {
    Q_OBJECT
public:
    explicit ToggleSwitch(const QString& accessibleName, QWidget* parent = nullptr);
    QSize sizeHint() const override { return {43, 26}; }

protected:
    void paintEvent(QPaintEvent*) override;
};

}  // namespace ludoris::desktop
