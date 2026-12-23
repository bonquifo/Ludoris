#pragma once
// The game overview that slides over the library (screen 18). Escape or a click outside closes it.
#include "app_controller.h"
#include "application/library.h"

#include <QWidget>

class QFrame;
class QLabel;
class QPushButton;
class QVBoxLayout;

namespace ludoris::desktop {

class Drawer : public QWidget {
    Q_OBJECT
public:
    Drawer(AppController& controller, QWidget* host);

    void open(const application::GameCard& game);
    void close();

signals:
    void closed(const ludoris::GameId& game);   // focus returns to this game
    void libraryChanged();                      // artwork changed or the game was removed
    void profileRequested();
    void reportRequested(const ludoris::SessionId& session);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void paintEvent(QPaintEvent*) override;
    void resizeEvent(QResizeEvent*) override;
    void mousePressEvent(QMouseEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    bool focusNextPrevChild(bool next) override;

private:
    void fill();
    void chooseArtwork();
    void locateProgram();
    void checkProgramFile();
    void reloadCard();
    void removeGame();
    void addRow(const QString& label, const QString& value);

    AppController& controller_;
    application::GameCard game_;
    QFrame* panel_ = nullptr;
    QWidget* cover_ = nullptr;
    QLabel* title_ = nullptr;
    QLabel* executable_ = nullptr;
    QLabel* error_ = nullptr;
    QLabel* notice_ = nullptr;
    QVBoxLayout* rows_ = nullptr;
    QPushButton* close_ = nullptr;
    QPushButton* report_ = nullptr;
    QPushButton* profile_ = nullptr;
    QPushButton* locate_ = nullptr;
};

}  // namespace ludoris::desktop
