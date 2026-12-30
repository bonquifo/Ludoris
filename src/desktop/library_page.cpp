#include "library_page.h"

#include "library_delegates.h"
#include "library_model.h"
#include "theme.h"
#include "widgets.h"

#include <QActionGroup>
#include <QButtonGroup>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QItemSelectionModel>
#include <QKeyEvent>
#include <QLineEdit>
#include <QListView>
#include <QMenu>
#include <QScrollBar>
#include <QStackedWidget>
#include <QTableView>
#include <QTimer>
#include <QVBoxLayout>

namespace ludoris::desktop {

namespace {

template <class T>
struct Choice {
    T value;
    const char* label;
};

constexpr Choice<GameFilter> kFilters[] = {
    {GameFilter::All, "All games"},
    {GameFilter::WithReports, "With reports"},
    {GameFilter::Inspected, "Files inspected"},
    {GameFilter::AddedOnly, "Added only"},
    {GameFilter::Missing, "File missing"},
};
constexpr Choice<GameSort> kSorts[] = {
    {GameSort::RecentActivity, "Recent activity"},
    {GameSort::Name, "Name A\xE2\x80\x93Z"},
    {GameSort::AvgFps, "Highest FPS"},
    {GameSort::OnePctLow, "Highest 1% low"},
    {GameSort::LastCapture, "Latest capture"},
};

template <class T, std::size_t N>
QPushButton* makePick(QWidget* parent, const QString& icon, const Choice<T> (&choices)[N], T current,
                      std::function<void(T)> chosen) {
    auto* button = makeButton({}, "pick", icon);
    auto* menu = new QMenu(button);
    auto* group = new QActionGroup(menu);
    for (const auto& choice : choices) {
        auto* action = menu->addAction(QString::fromUtf8(choice.label));
        action->setCheckable(true);
        action->setData(static_cast<int>(choice.value));
        action->setChecked(choice.value == current);
        group->addAction(action);
        if (choice.value == current) button->setText(QStringLiteral(" ") + action->text() + QStringLiteral("  \u25BE"));
    }
    QObject::connect(menu, &QMenu::triggered, parent, [button, chosen](QAction* action) {
        button->setText(QStringLiteral(" ") + action->text() + QStringLiteral("  \u25BE"));
        chosen(static_cast<T>(action->data().toInt()));
    });
    button->setMenu(menu);
    return button;
}

void choose(QPushButton* pick, int value) {
    for (auto* action : pick->menu()->actions())
        if (action->data().toInt() == value) action->trigger();
}

QWidget* makeMessage(const QString& title, const QString& detail, QPushButton* action, QLabel** detailOut = nullptr) {
    auto* panel = makePanel();
    auto* layout = new QVBoxLayout(panel);
    layout->setSpacing(10);
    layout->addStretch();
    auto* heading = makeLabel(title, "h2");
    heading->setAlignment(Qt::AlignCenter);
    layout->addWidget(heading);
    auto* body = makeLabel(detail, "secondary", true);
    body->setAlignment(Qt::AlignCenter);
    layout->addWidget(body);
    if (detailOut) *detailOut = body;
    if (action) {
        layout->addSpacing(10);
        layout->addWidget(action, 0, Qt::AlignHCenter);
    }
    layout->addStretch();
    return panel;
}

}  // namespace

LibraryPage::LibraryPage(AppController& controller, QWidget* parent) : QWidget(parent), controller_(controller) {
    setObjectName("page");
    request_.search = controller_.preference("layout.search", "");
    request_.filter = parseEnum<GameFilter>(controller_.preference("layout.filter", "all")).value_or(GameFilter::All);
    request_.sort = parseEnum<GameSort>(controller_.preference("layout.sort", "recent_activity")).value_or(GameSort::RecentActivity);
    const bool listLayout = controller_.preference("layout.view", "grid") == "list";

    auto* page = new QVBoxLayout(this);
    page->setContentsMargins(32, 27, 32, 24);
    page->setSpacing(21);

    auto* heading = new QHBoxLayout;
    heading->setSpacing(14);
    heading->addWidget(makeLabel(tr("My games"), "h1"));
    count_ = makeLabel({}, "countBadge");
    count_->setAccessibleName(tr("Number of games"));
    heading->addWidget(count_, 0, Qt::AlignVCenter);
    heading->addStretch();
    auto* add = makeButton(tr("Add game"), "primary", "plus");
    connect(add, &QPushButton::clicked, this, &LibraryPage::addGameRequested);
    heading->addWidget(add);
    page->addLayout(heading);

    auto* bar = new QHBoxLayout;
    bar->setSpacing(12);
    search_ = new QLineEdit;
    search_->setPlaceholderText(tr("Search games"));
    search_->setAccessibleName(tr("Search games"));
    search_->setClearButtonEnabled(true);
    search_->addAction(theme::icon("search", theme::kSecondary), QLineEdit::LeadingPosition);
    search_->setMaxLength(256);
    search_->setMinimumWidth(170);
    search_->setMaximumWidth(325);
    search_->setText(QString::fromStdString(request_.search));
    bar->addWidget(search_, 8);
    filter_ = makePick<GameFilter>(this, "filter", kFilters, request_.filter, [this](GameFilter value) {
        request_.filter = value;
        controller_.setPreference("layout.filter", std::string(toString(value)));
        reload();
    });
    filter_->setAccessibleName(tr("Filter games"));
    bar->addWidget(filter_);
    bar->addStretch(1);
    sort_ = makePick<GameSort>(this, "sort", kSorts, request_.sort, [this](GameSort value) {
        request_.sort = value;
        controller_.setPreference("layout.sort", std::string(toString(value)));
        reload();
    });
    sort_->setAccessibleName(tr("Sort games"));
    bar->addWidget(sort_);

    auto* segmented = new QFrame;
    segmented->setObjectName("segmented");
    auto* segments = new QHBoxLayout(segmented);
    segments->setContentsMargins(3, 3, 3, 3);
    segments->setSpacing(2);
    auto* group = new QButtonGroup(this);
    gridButton_ = makeButton(tr("Grid"), "segment", "games");
    listButton_ = makeButton(tr("List"), "segment", "list");
    for (auto* button : {gridButton_, listButton_}) {
        button->setCheckable(true);
        group->addButton(button);
        segments->addWidget(button);
    }
    (listLayout ? listButton_ : gridButton_)->setChecked(true);
    bar->addWidget(segmented);
    page->addLayout(bar);

    model_ = new LibraryModel(this);
    cards_ = new CardDelegate(*model_, this);
    rows_ = new RowDelegate(*model_, this);

    grid_ = new QListView;
    grid_->setModel(model_);
    grid_->setItemDelegate(cards_);
    grid_->setViewMode(QListView::IconMode);
    grid_->setResizeMode(QListView::Adjust);
    grid_->setMovement(QListView::Static);
    grid_->setUniformItemSizes(true);
    grid_->setSelectionMode(QAbstractItemView::SingleSelection);
    grid_->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    grid_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    grid_->verticalScrollBar()->setSingleStep(32);
    grid_->setMouseTracking(true);
    grid_->viewport()->setAttribute(Qt::WA_Hover);
    grid_->setAccessibleName(tr("Games"));
    selection_ = grid_->selectionModel();

    list_ = new QTableView;
    list_->setModel(model_);
    delete list_->selectionModel();
    list_->setSelectionModel(selection_);
    list_->setItemDelegate(rows_);
    list_->setSelectionMode(QAbstractItemView::SingleSelection);
    list_->setSelectionBehavior(QAbstractItemView::SelectRows);
    list_->setShowGrid(false);
    list_->setTabKeyNavigation(false);
    list_->verticalHeader()->hide();
    list_->verticalHeader()->setDefaultSectionSize(RowDelegate::kRowHeight);
    list_->horizontalHeader()->setSectionsClickable(false);
    list_->horizontalHeader()->setHighlightSections(false);
    list_->horizontalHeader()->setSectionResizeMode(QHeaderView::Fixed);
    list_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    list_->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    list_->verticalScrollBar()->setSingleStep(32);
    list_->setMouseTracking(true);
    list_->setAccessibleName(tr("Games"));

    auto* clear = makeButton(tr("Clear search and filters"));
    connect(clear, &QPushButton::clicked, this, &LibraryPage::clearFilters);
    noMatches_ = makeMessage(tr("No matching games"), tr("Try a different name or remove the current filter."), clear);
    auto* first = makeButton(tr("Add game"), "primary", "plus");
    connect(first, &QPushButton::clicked, this, &LibraryPage::addGameRequested);
    empty_ = makeMessage(tr("No games yet"),
                         tr("Add a game by choosing its program file or folder. Ludoris only reads what you choose."), first);
    auto* retry = makeButton(tr("Try again"));
    connect(retry, &QPushButton::clicked, this, &LibraryPage::reload);
    failed_ = makeMessage(tr("The library could not be read"), {}, retry, &failure_);

    stack_ = new QStackedWidget;
    for (QWidget* view : {static_cast<QWidget*>(grid_), static_cast<QWidget*>(list_), noMatches_, empty_, failed_})
        stack_->addWidget(view);
    page->addWidget(stack_, 1);

    typing_ = new QTimer(this);
    typing_->setSingleShot(true);
    typing_->setInterval(150);
    connect(typing_, &QTimer::timeout, this, [this] {
        request_.search = search_->text().toStdString();
        controller_.setPreference("layout.search", request_.search);
        reload();
    });
    connect(search_, &QLineEdit::textChanged, this, [this] { typing_->start(); });
    connect(group, &QButtonGroup::buttonClicked, this, [this](QAbstractButton* button) {
        controller_.setPreference("layout.view", button == listButton_ ? "list" : "grid");
        updateStack();
    });

    const auto activate = [this](const QModelIndex& index) {
        if (const auto* game = model_->card(index)) emit gameActivated(*game);
    };
    connect(grid_, &QListView::clicked, this, activate);
    connect(list_, &QTableView::clicked, this, activate);
    grid_->installEventFilter(this);
    list_->installEventFilter(this);
    grid_->viewport()->installEventFilter(this);
    list_->viewport()->installEventFilter(this);

    updateStack();
    reload();

    auto* footer = new QHBoxLayout;
    footer->setSpacing(10);
    footer->addWidget(makeIcon("clock", theme::kSecondary, 17));
    footer->addWidget(makeLabel(tr("Figures are over each game\xE2\x80\x99s recordings with its current setup, or its latest analysed one."), "note"));
    footer->addStretch();
    auto* history = makeButton(tr("Session history") + QStringLiteral("  \u2192"), "link");
    connect(history, &QPushButton::clicked, this, &LibraryPage::historyRequested);
    footer->addWidget(history);
    page->addLayout(footer);
}

bool LibraryPage::failedToLoad() const { return stack_->currentWidget() == failed_; }

bool LibraryPage::eventFilter(QObject* watched, QEvent* event) {
    if ((watched == grid_ || watched == list_) && event->type() == QEvent::KeyPress) {
        const auto key = static_cast<QKeyEvent*>(event)->key();
        if (key == Qt::Key_Return || key == Qt::Key_Enter || key == Qt::Key_Space) {
            if (const auto* game = model_->card(selection_->currentIndex())) {
                emit gameActivated(*game);
                return true;
            }
        }
    }
    // Tabbing into a view selects its first game so the focus is visible.
    if ((watched == grid_ || watched == list_) && event->type() == QEvent::FocusIn && !selection_->currentIndex().isValid() &&
        model_->rowCount() > 0 && static_cast<QFocusEvent*>(event)->reason() != Qt::MouseFocusReason)
        selection_->setCurrentIndex(model_->index(0, 0), QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    if (watched == grid_->viewport() && event->type() == QEvent::Resize) resizeViews();
    if (watched == list_->viewport()) {
        if (event->type() == QEvent::Resize) resizeViews();
        if (event->type() == QEvent::MouseMove || event->type() == QEvent::Leave) {
            const int row = event->type() == QEvent::Leave
                                ? -1
                                : list_->rowAt(static_cast<QMouseEvent*>(event)->position().toPoint().y());
            rows_->setHoveredRow(row);
            list_->viewport()->update();
        }
    }
    return QWidget::eventFilter(watched, event);
}

void LibraryPage::resizeViews() {
    // Grid: as many columns as fit, then stretched to fill. The reference window shows four.
    const int width = grid_->viewport()->width() + CardDelegate::kGap;
    const int columns = std::max(1, width / (232 + CardDelegate::kGap));
    const int card = std::max(232, (width - 1) / columns - CardDelegate::kGap);
    cards_->setCardWidth(card);
    grid_->setGridSize({card + CardDelegate::kGap, CardDelegate::kCardHeight + CardDelegate::kGap});

    // List: the catalogue's column proportions (3.2 : 1.4 : 1 : 1 : 1.48 and a 40 px chevron).
    const int available = list_->viewport()->width() - 40;
    const double weights[] = {3.2, 1.4, 1.0, 1.0, 1.48};
    int used = 0;
    for (int column = 0; column < 5; ++column) {
        const int size = column == 4 ? available - used : static_cast<int>(available * weights[column] / 8.08);
        list_->setColumnWidth(column, size);
        used += size;
    }
    list_->setColumnWidth(LibraryModel::Open, 40);
}

void LibraryPage::reload() {
    const quint64 generation = ++generation_;
    storage::Store* store = &controller_.store();
    controller_.run(
        [store, request = request_] { return application::loadLibrary(*store, request, application::systemNow()); },
        [this, generation](Result<application::LibraryView> result) {
            if (generation != generation_) return;   // a newer search replaced this one
            loadedOnce_ = true;
            if (!result) {
                failure_->setText(QString::fromStdString(result.error().userMessage));
                stack_->setCurrentWidget(failed_);
            } else {
                show(std::move(result.value()));
            }
            emit loaded();
        });
}

void LibraryPage::show(application::LibraryView view) {
    std::optional<GameId> selected;
    if (const auto* game = model_->card(selection_->currentIndex())) selected = game->id;
    const auto shown = static_cast<int>(view.games.size());
    total_ = view.total;
    model_->setGames(std::move(view.games));
    count_->setText(shown == total_ ? QString::number(total_) : tr("%1 of %2").arg(shown).arg(total_));
    count_->setVisible(total_ > 0);
    if (selected) {
        if (const int row = model_->rowOf(*selected); row >= 0)
            selection_->setCurrentIndex(model_->index(row, 0), QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    }
    updateStack();
}

void LibraryPage::updateStack() {
    QWidget* view = listButton_->isChecked() ? static_cast<QWidget*>(list_) : static_cast<QWidget*>(grid_);
    if (loadedOnce_ && model_->rowCount() == 0) view = total_ == 0 ? empty_ : noMatches_;
    stack_->setCurrentWidget(view);
}

void LibraryPage::clearFilters() {
    search_->clear();
    typing_->stop();
    request_.search.clear();
    controller_.setPreference("layout.search", "");
    choose(filter_, static_cast<int>(GameFilter::All));   // reloads
    search_->setFocus();
}

void LibraryPage::focusGame(const GameId& id) {
    const int row = model_->rowOf(id);
    if (row < 0) return;
    selection_->setCurrentIndex(model_->index(row, 0), QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    (listButton_->isChecked() ? static_cast<QWidget*>(list_) : static_cast<QWidget*>(grid_))->setFocus(Qt::OtherFocusReason);
}

void LibraryPage::setLayoutName(const QString& name) {
    (name == "list" ? listButton_ : gridButton_)->click();
}

void LibraryPage::setSearch(const QString& text) {
    search_->setText(text);
    typing_->stop();
    request_.search = text.toStdString();
    reload();
}

void LibraryPage::setFilter(GameFilter filter) { choose(filter_, static_cast<int>(filter)); }

int LibraryPage::shownGames() const { return model_->rowCount(); }

}  // namespace ludoris::desktop
