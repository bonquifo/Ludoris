#pragma once
// "My games": search, filter, sort and the two layouts over one shared model.
#include "app_controller.h"
#include "application/library.h"

#include <QWidget>

class QItemSelectionModel;
class QLineEdit;
class QListView;
class QStackedWidget;
class QTableView;
class QTimer;
class QLabel;
class QPushButton;

namespace ludoris::desktop {

class CardDelegate;
class LibraryModel;
class RowDelegate;

class LibraryPage : public QWidget {
    Q_OBJECT
public:
    LibraryPage(AppController& controller, QWidget* parent = nullptr);

    void reload();
    // Gives the keyboard back to the game it came from.
    void focusGame(const GameId& id);
    // Test and screenshot hooks: the same controls the player uses.
    void setLayoutName(const QString& name);
    void setSearch(const QString& text);
    void setFilter(GameFilter filter);
    bool failedToLoad() const;       // the library could not be read
    int shownGames() const;

signals:
    void gameActivated(const ludoris::application::GameCard& game);
    void addGameRequested();
    void historyRequested();
    void loaded();

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void clearFilters();
    void show(application::LibraryView view);
    void resizeViews();
    void updateStack();

    AppController& controller_;
    application::LibraryRequest request_;
    int total_ = 0;
    bool loadedOnce_ = false;
    quint64 generation_ = 0;

    LibraryModel* model_ = nullptr;
    QItemSelectionModel* selection_ = nullptr;
    CardDelegate* cards_ = nullptr;
    RowDelegate* rows_ = nullptr;
    QListView* grid_ = nullptr;
    QTableView* list_ = nullptr;
    QStackedWidget* stack_ = nullptr;
    QWidget* noMatches_ = nullptr;
    QWidget* empty_ = nullptr;
    QWidget* failed_ = nullptr;
    QLabel* failure_ = nullptr;
    QLabel* count_ = nullptr;
    QLineEdit* search_ = nullptr;
    QPushButton* filter_ = nullptr;
    QPushButton* sort_ = nullptr;
    QPushButton* gridButton_ = nullptr;
    QPushButton* listButton_ = nullptr;
    QTimer* typing_ = nullptr;
};

}  // namespace ludoris::desktop
