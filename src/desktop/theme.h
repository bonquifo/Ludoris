#pragma once
// Colours, type, icons and the style sheet of the design catalogue (docs/handoff).
#include <QColor>
#include <QFont>
#include <QIcon>
#include <QString>

namespace ludoris::desktop::theme {

inline const QColor kBg{0x10, 0x13, 0x16};
inline const QColor kChrome{0x15, 0x18, 0x1b};
inline const QColor kPanel{0x19, 0x1d, 0x20};
inline const QColor kLine{0x30, 0x35, 0x39};
inline const QColor kText{0xf4, 0xf6, 0xf7};
inline const QColor kSecondary{0xaf, 0xb9, 0xc1};
inline const QColor kLime{0xc0, 0xf5, 0x72};
inline const QColor kBlue{0x86, 0xc5, 0xff};
inline const QColor kOrange{0xff, 0xb2, 0x70};
inline const QColor kRed{0xff, 0x6b, 0x6b};
inline const QColor kViolet{0xc0, 0xab, 0xff};

// A "Segoe UI" font sized in design pixels.
QFont font(int pixels, int weight = QFont::Normal, double letterSpacing = 0);

// A line icon of the catalogue ("games", "chip", "plus", ...), stroked in `color` at any scale.
QIcon icon(const QString& name, const QColor& color);
// The lime Ludoris mark.
QIcon mark();

QString styleSheet();

}  // namespace ludoris::desktop::theme
