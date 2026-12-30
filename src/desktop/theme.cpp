#include "theme.h"

#include <QHash>
#include <QIconEngine>
#include <QPainter>
#include <QSvgRenderer>

namespace ludoris::desktop::theme {

namespace {

const QHash<QString, QByteArray>& paths() {
    static const QHash<QString, QByteArray> table{
        {"games", "M3 3h7v7H3zM14 3h7v7h-7zM3 14h7v7H3zM14 14h7v7h-7z"},
        {"chip", "M5 5h14v14H5zM9 9h6v6H9zM9 2v3m6-3v3m-6 14v3m6-3v3M2 9h3m-3 6h3m14-6h3m-3 6h3"},
        {"trace", "M2 12h5l3-9 4 18 3-9h5"},
        {"file", "M5 2h9l5 5v15H5zM14 2v6h5M9 13h6M9 17h4"},
        {"clock", "M3 12a9 9 0 1 0 2-6L3 9M3 4v5h5M12 7v6l3 2"},
        {"compare", "M4 20V9h5v11zM15 20V4h5v16z"},
        {"tune", "M3 6h5m5 0h8M3 12h10m5 0h3M3 18h3m5 0h10M8 4h5v4H8zM13 10h5v4h-5zM6 16h5v4H6z"},
        {"arrow", "M4 12h16m-7-7 7 7-7 7"},
        {"back", "M20 12H4m7-7-7 7 7 7"},
        {"plus", "M12 4v16M4 12h16"},
        {"ring", "M21 12a9 9 0 1 1-18 0 9 9 0 1 1 18 0M16 12a4 4 0 1 1-8 0 4 4 0 1 1 8 0"},
        {"shield", "M12 2 3 6v6q1 7 9 10 8-3 9-10V6zM8 12l3 3 5-6"},
        {"check", "M4 13l5 5L20 6"},
        {"scan", "M3 8V3h5m8 0h5v5m0 8v5h-5m-8 0H3v-5M2 12h20"},
        {"gpu", "M2 5h20v13H2zM5 18v2h9v-2M11 11.5a3 3 0 1 1-6 0 3 3 0 1 1 6 0M19 11.5a3 3 0 1 1-6 0 3 3 0 1 1 6 0"},
        {"ram", "M2 6h20v11H2zM6 10v3m4-3v3m4-3v3m4-3v3M5 17v2m4-2v2m6-2v2m4-2v2"},
        {"disk", "M3 4h18v16H3zM3 14h18m-14 3h2"},
        {"folder", "M2 5h8l2 3h10v12H2z"},
        {"close", "M5 5l14 14M5 19L19 5"},
        {"min", "M4 12h16"},
        {"max", "M5 5h14v14H5z"},
        {"down", "M6 9l6 6 6-6"},
        {"flag", "M5 22V3m0 1q4-3 8 0t8 0v10q-4 3-8 0t-8 0"},
        {"stop", "M5 5h14v14H5z"},
        {"chart", "M3 3v17h18M6 14l4-5 4 3 6-7"},
        {"search", "M17 10a7 7 0 1 1-14 0 7 7 0 1 1 14 0m-2 5 6 6"},
        {"layers", "M2 7l10-5 10 5-10 5zM2 12l10 5 10-5M2 17l10 5 10-5"},
        {"pc", "M2 4h20v13H2zM12 17v4m-5 0h10"},
        {"list", "M8 5h13M8 12h13M8 19h13M3 5h.5M3 12h.5M3 19h.5"},
        {"sort", "M4 5h11M4 11h8M4 17h5M18 6v15m-4-4 4 4 4-4"},
        {"filter", "M3 4h18l-7 8v6l-4 2v-8z"},
        {"forward", "M9 5l7 7-7 7"},
    };
    return table;
}

class SvgIconEngine : public QIconEngine {
public:
    explicit SvgIconEngine(QByteArray svg) : svg_(std::move(svg)) {}

    void paint(QPainter* painter, const QRect& rect, QIcon::Mode mode, QIcon::State) override {
        QSvgRenderer renderer(svg_);
        painter->save();
        if (mode == QIcon::Disabled) painter->setOpacity(0.4);
        renderer.render(painter, QRectF(rect));
        painter->restore();
    }
    QPixmap pixmap(const QSize& size, QIcon::Mode mode, QIcon::State state) override {
        return scaledPixmap(size, mode, state, 1.0);
    }
    QPixmap scaledPixmap(const QSize& size, QIcon::Mode mode, QIcon::State state, qreal scale) override {
        QPixmap result(size * scale);
        result.fill(Qt::transparent);
        QPainter painter(&result);
        paint(&painter, QRect(QPoint(0, 0), size * scale), mode, state);
        painter.end();
        result.setDevicePixelRatio(scale);
        return result;
    }
    QIconEngine* clone() const override { return new SvgIconEngine(svg_); }

private:
    QByteArray svg_;
};

}  // namespace

QFont font(int pixels, int weight, double letterSpacing) {
    QFont f(QStringLiteral("Segoe UI"));
    f.setPixelSize(pixels);
    f.setWeight(static_cast<QFont::Weight>(weight));
    if (letterSpacing != 0) f.setLetterSpacing(QFont::AbsoluteSpacing, letterSpacing);
    f.setFeature(QFont::Tag("tnum"), 1);
    return f;
}

QIcon icon(const QString& name, const QColor& color) {
    const QByteArray svg = "<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 24 24' fill='none' stroke='" +
                           color.name().toLatin1() +
                           "' stroke-width='1.7' stroke-linecap='round' stroke-linejoin='round'><path d='" +
                           paths().value(name) + "'/></svg>";
    return QIcon(new SvgIconEngine(svg));
}

QIcon mark() {
    const QByteArray svg = "<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 30 30' fill='" + kLime.name().toLatin1() +
                           "'><path d='M8 2h7L8 22h19l-3 6H0zM19 2h7l-6 16h-7z'/></svg>";
    return QIcon(new SvgIconEngine(svg));
}

QString styleSheet() {
    return QStringLiteral(R"qss(
QWidget { color: #f4f6f7; font-family: "Segoe UI"; font-size: 15px; }
QWidget#window, QWidget#page { background: #101316; }
QWidget#topBar, QWidget#sideNav { background: #15181b; }
QWidget#topBar { border-bottom: 1px solid #303539; }
QWidget#sideNav { border-right: 1px solid #303539; }
QToolTip { background: #202529; color: #f4f6f7; border: 1px solid #363c40; padding: 4px 8px; }

QLabel#brand { font-size: 21px; font-weight: 700; letter-spacing: 2px; }
QLabel#eyebrow { font-family: Consolas; font-size: 13px; font-weight: 700; letter-spacing: 1px; color: #8f9aa2; }
QLabel#h1 { font-size: 33px; font-weight: 600; }
QLabel#h2 { font-size: 20px; font-weight: 600; }
QLabel#h3 { font-size: 17px; font-weight: 600; }
QLabel#title { font-size: 25px; font-weight: 600; }
QLabel#secondary { color: #afb9c1; }
QLabel#note { color: #a4afb7; font-size: 14px; }
QLabel#countBadge { color: #ccd2d6; border: 1px solid #383d42; background: #212528; font-size: 14px;
                    border-radius: 6px; padding: 2px 9px; }
QLabel#error { color: #ffafa3; }
QLabel#code { font-family: Consolas; color: #86c5ff; }
QLabel#tag { font-size: 13px; font-weight: 600; border-radius: 5px; padding: 4px 9px; background: #23282b; color: #c1c9ce; }
QLabel#tag[tone="good"] { background: #252e22; color: #c0f572; }
QLabel#tag[tone="warn"] { background: #2c2620; color: #ffb270; }
QWidget#bare { background: transparent; }
QPushButton[variant="choice"] { background: transparent; border: 1px solid transparent; border-bottom: 1px solid #303539;
                                border-radius: 7px; padding: 0; min-height: 70px; text-align: left; }
QPushButton[variant="choice"]:hover { background: #21272a; }
QPushButton[variant="choice"]:checked { background: #222b20; border: 1px solid #90b65e; }
QPushButton[variant="choice"]:focus { border: 2px solid #c0f572; }
QPlainTextEdit#code { background: #101518; border: none; border-radius: 8px; padding: 10px; font-family: Consolas;
                      color: #86c5ff; }
QPlainTextEdit#code:focus { border: 2px solid #c0f572; }

QFrame#panel { background: #191d20; border: 1px solid #303539; border-radius: 10px; }
QFrame#dropZone { background: #15191c; border: 1px dashed #56636a; border-radius: 9px; }
QFrame#rule { background: #303539; max-height: 1px; min-height: 1px; border: none; }

QPushButton { background: #22272b; border: 1px solid #3b4348; border-radius: 7px; min-height: 39px; padding: 0 16px;
              font-weight: 600; }
QPushButton:hover { background: #303538; }
QPushButton:focus { border: 2px solid #c0f572; }
QPushButton:disabled { color: #6f787e; background: #1c2023; border-color: #2b3135; }
QPushButton[variant="primary"] { background: #c0f572; border-color: #c0f572; color: #172009; }
QPushButton[variant="primary"]:hover { background: #caf784; }
QPushButton[variant="primary"]:focus { border: 2px solid #f4f6f7; }
QPushButton[variant="primary"]:disabled { background: #4a5a34; border-color: #4a5a34; color: #9aa28f; }
QPushButton[variant="link"] { background: transparent; border: 2px solid transparent; color: #c0f572; min-height: 24px;
                              padding: 0 4px; }
QPushButton[variant="link"]:focus { border: 2px solid #c0f572; }
QPushButton[variant="ghost"] { background: transparent; border: 2px solid transparent; min-height: 28px; padding: 0 6px; }
QPushButton[variant="ghost"]:hover { background: #303538; }
QPushButton[variant="ghost"]:focus { border: 2px solid #c0f572; }

QPushButton[variant="nav"] { text-align: left; background: transparent; border: 2px solid transparent; color: #b9c0c6;
                             min-height: 42px; padding: 0 12px; font-size: 16px; font-weight: 500; }
QPushButton[variant="nav"]:hover { background: #303538; }
QPushButton[variant="nav"]:checked { background: #293327; color: #c0f572; font-weight: 600; }
QPushButton[variant="nav"]:focus { border: 2px solid #c0f572; }

QPushButton[variant="tab"] { background: transparent; border: none; border-bottom: 2px solid transparent; border-radius: 0;
                             color: #b9c0c6; min-height: 36px; padding: 0 6px; font-weight: 600; }
QPushButton[variant="tab"]:hover { color: #f4f6f7; }
QPushButton[variant="tab"]:checked { color: #f4f6f7; border-bottom: 2px solid #c0f572; }
QPushButton[variant="tab"]:focus { color: #c0f572; border-bottom: 2px solid #c0f572; }

QPushButton[variant="pick"] { background: #181c1f; border: 1px solid #363c40; border-radius: 8px; min-height: 41px;
                              padding: 0 14px; font-weight: 400; }
QPushButton[variant="pick"]:hover { background: #262b30; }
QPushButton[variant="pick"]:focus { border: 2px solid #c0f572; }
QPushButton[variant="pick"]::menu-indicator { image: none; width: 0; }

QFrame#segmented { background: #181c1f; border: 1px solid #363c40; border-radius: 8px; }
QPushButton[variant="segment"] { background: transparent; border: 2px solid transparent; border-radius: 5px;
                                 min-height: 31px; padding: 0 12px; font-weight: 500; }
QPushButton[variant="segment"]:checked { background: #343e30; color: #c0f572; }
QPushButton[variant="segment"]:focus { border: 2px solid #c0f572; }

QLineEdit { background: #181c1f; border: 1px solid #363c40; border-radius: 8px; min-height: 41px; padding: 0 8px;
            selection-background-color: #4d6b2a; }
QLineEdit:focus { border: 2px solid #c0f572; }

QMenu { background: #202528; border: 1px solid #363c40; border-radius: 8px; padding: 4px; }
QMenu::item { padding: 8px 28px 8px 14px; border-radius: 5px; }
QMenu::item:selected { background: #343e30; color: #c0f572; }

QAbstractItemView { background: transparent; border: none; outline: none; }
QTableView { background: #191d20; border: 1px solid #343a40; border-radius: 10px; }
QHeaderView { background: transparent; border: none; }
QHeaderView::section { background: #202529; color: #bfc8cd; border: none; padding: 0 12px; min-height: 46px;
                       font-size: 14px; font-weight: 500; }
QHeaderView::section:first { padding-left: 24px; border-top-left-radius: 9px; }
QHeaderView::section:last { border-top-right-radius: 9px; }

QScrollArea { background: transparent; border: none; }
QScrollBar:vertical { background: transparent; width: 10px; margin: 0; }
QScrollBar::handle:vertical { background: #3b4348; border-radius: 4px; min-height: 32px; margin: 1px; }
QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical,
QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical { background: none; border: none; height: 0; }

QProgressBar { background: #353b40; border: none; border-radius: 3px; max-height: 6px; min-height: 6px; }
QProgressBar::chunk { background: #c0f572; border-radius: 3px; }
QRadioButton { padding: 4px 0; spacing: 10px; }
QRadioButton:focus { color: #c0f572; }

QDialog, QMessageBox, QInputDialog { background: #101316; }
QComboBox, QSpinBox { background: #181c1f; border: 1px solid #363c40; border-radius: 8px; min-height: 34px; padding: 0 8px;
                      selection-background-color: #4d6b2a; }
QComboBox:focus, QSpinBox:focus { border: 2px solid #c0f572; }
QComboBox:disabled, QSpinBox:disabled { color: #6f787e; }
QComboBox QAbstractItemView { background: #202528; border: 1px solid #363c40; selection-background-color: #343e30;
                              selection-color: #c0f572; }
QMenu::separator { height: 1px; background: #303539; margin: 4px 8px; }
)qss");
}

}  // namespace ludoris::desktop::theme
