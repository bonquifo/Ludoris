#include "recent_page.h"

#include "application/format.h"
#include "library_delegates.h"
#include "performance_pages.h"
#include "widgets.h"

#include <QComboBox>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QMenu>
#include <QPainter>
#include <QTimer>
#include <QVBoxLayout>

namespace ludoris::desktop {

namespace {

class Thumbnail : public QWidget {
public:
    explicit Thumbnail(const application::RecentRow& row) {
        card_.artworkPath = row.artworkPath;
        card_.initials = row.initials;
        setFixedSize(64, 49);
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter painter(this);
        paintCover(painter, rect(), card_, 6);
    }

private:
    application::GameCard card_;
};

}  // namespace

RecentPage::RecentPage(AppController& controller, QWidget* parent) : Page(tr("Recent sessions"), parent), controller_(controller) {}

void RecentPage::open() {
    shown_ = 50;
    searching_ = false;
    load();
}

void RecentPage::load() {
    const quint64 ticket = begin(tr("Loading sessions\xE2\x80\xA6"));
    setSubtitle(tr("Every game, newest first"));
    AppController* c = &controller_;
    application::RecentRequest request = request_;
    request.limit = shown_;
    controller_.run(
        [c, request] { return loadedFrom(application::loadRecentSessions(c->store(), request, application::systemNow())); },
        [this, ticket](Loaded<application::RecentView> loaded) {
            if (!current(ticket)) return;
            setStatus(loaded.error);
            if (loaded.view) show(*loaded.view);
            emit this->loaded();
        });
}

void RecentPage::show(const application::RecentView& view) {
    auto* filters = new QHBoxLayout;
    filters->setSpacing(10);
    auto* game = new QComboBox;
    game->setAccessibleName(tr("Game"));
    game->addItem(tr("Every game"), QString());
    for (const auto& [id, title] : view.games) game->addItem(qs(title), qs(id.toString()));
    if (request_.game) game->setCurrentIndex(std::max(0, game->findData(qs(request_.game->toString()))));
    connect(game, &QComboBox::activated, this, [this, game](int index) {
        const QString id = game->itemData(index).toString();
        request_.game.reset();
        if (!id.isEmpty())
            if (const auto parsed = GameId::parse(id.toStdString())) request_.game = *parsed;
        shown_ = 50;
        load();
    });
    filters->addWidget(game);
    auto* kind = new QComboBox;
    kind->setAccessibleName(tr("Kind of recording"));
    kind->addItem(tr("Every kind"));
    kind->addItem(tr("Baseline"));
    kind->addItem(tr("Detailed"));
    kind->setCurrentIndex(!request_.kind ? 0 : *request_.kind == SessionKind::Baseline ? 1 : 2);
    connect(kind, &QComboBox::activated, this, [this](int index) {
        request_.kind.reset();
        if (index == 1) request_.kind = SessionKind::Baseline;
        if (index == 2) request_.kind = SessionKind::Detailed;
        shown_ = 50;
        load();
    });
    filters->addWidget(kind);
    auto* search = new QLineEdit;
    search->setPlaceholderText(tr("Search by title"));
    search->setAccessibleName(tr("Search by title"));
    search->setText(qs(request_.search));
    connect(search, &QLineEdit::returnPressed, this, [this, search] {
        request_.search = search->text().trimmed().toStdString();
        searching_ = true;
        shown_ = 50;
        load();
    });
    filters->addWidget(search, 1);
    body()->addLayout(filters);
    if (searching_) QTimer::singleShot(0, search, [search] { search->setFocus(Qt::OtherFocusReason); });

    if (view.rows.empty()) {
        body()->addWidget(makeLabel(view.games.empty() ? tr("Nothing has been recorded yet. Record a game and it is listed here.")
                                                       : tr("No recording matches these filters."),
                                    "secondary", true));
        body()->addStretch();
        return;
    }
    auto* panel = makePanel();
    auto* list = new QVBoxLayout(panel);
    list->setContentsMargins(18, 8, 18, 8);
    list->setSpacing(0);
    bool first = true;
    for (const auto& row : view.rows) {
        if (!first) list->addWidget(makeRule());
        first = false;
        addRow(list, row);
    }
    body()->addWidget(panel);
    if (static_cast<int>(view.rows.size()) < view.total) {
        auto* more = makeButton(tr("Show more (%1 of %2 shown)").arg(view.rows.size()).arg(view.total), {});
        more->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
        connect(more, &QPushButton::clicked, this, [this] {
            shown_ += 50;
            load();
        });
        body()->addWidget(more, 0, Qt::AlignHCenter);
    }
    body()->addStretch();
}

void RecentPage::addRow(QVBoxLayout* into, const application::RecentRow& row) {
    Destination destination;
    destination.screen = Screen::Report;
    destination.game = row.game;
    destination.session = row.session;

    auto* line = new QWidget;
    line->setObjectName("bare");
    auto* layout = new QHBoxLayout(line);
    layout->setContentsMargins(0, 10, 0, 10);
    layout->setSpacing(14);
    layout->addWidget(new Thumbnail(row), 0, Qt::AlignVCenter);

    auto* open = new QPushButton;
    open->setProperty("variant", "choice");
    open->setCursor(Qt::PointingHandCursor);
    open->setAutoDefault(true);
    const QString when = qs(row.when + application::kDot + row.length);
    open->setAccessibleName(tr("%1, %2. Open the report").arg(qs(row.title), when));
    auto* words = new QVBoxLayout(open);
    words->setContentsMargins(10, 6, 10, 6);
    words->setSpacing(2);
    words->addWidget(new ElidedLabel(qs(row.title), "h3"));
    QStringList about;
    if (!row.launcherText.empty()) about << qs(row.launcherText);
    about << when << qs(row.runTitle);
    if (row.kind == SessionKind::Detailed) about << tr("Detailed");
    if (row.imported) about << tr("Another PC");
    if (row.state != "Complete") about << qs(row.state);
    words->addWidget(new ElidedLabel(about.join(QStringLiteral(" \u00B7 ")), "note"));
    if (!row.topFinding.empty()) words->addWidget(new ElidedLabel(qs(row.topFinding), "secondary"));
    for (auto* child : open->findChildren<QWidget*>()) child->setAttribute(Qt::WA_TransparentForMouseEvents);
    open->setMinimumHeight(72);
    connect(open, &QPushButton::clicked, this, [this, destination] { emit navigate(destination); });
    layout->addWidget(open, 1);

    const auto figure = [layout](const QString& label, const QString& value) {
        auto* column = new QVBoxLayout;
        column->setSpacing(2);
        column->addWidget(makeLabel(label, "eyebrow"));
        column->addWidget(makeLabel(value, "h3"));
        layout->addLayout(column);
    };
    figure(tr("AVG"), qs(application::number(row.avgFps)));
    figure(tr("1% LOW"), qs(application::number(row.onePercentLowFps)));
    if (row.shownFps) figure(tr("SHOWN"), qs(application::number(row.shownFps)));

    auto* more = makeButton(QStringLiteral("\u22EF"), "ghost");
    more->setAccessibleName(tr("More actions for %1 %2").arg(qs(row.title), when));
    connect(more, &QPushButton::clicked, this, [this, more, destination, session = row.session] {
        QMenu menu;
        menu.addAction(tr("Open report"), this, [this, destination] { emit navigate(destination); });
        menu.addAction(tr("Export\xE2\x80\xA6"), this, [this, session] {
            exportSessionDialog(this, controller_, session, [this](const QString& text) { setStatus(text); });
        });
        menu.addSeparator();
        menu.addAction(tr("Delete\xE2\x80\xA6"), this, [this, session] {
            confirmRemoveSession(this, controller_, session, [this](const QString& error) {
                load();
                if (!error.isEmpty()) setStatus(error);
            });
        });
        menu.exec(more->mapToGlobal(QPoint(0, more->height())));
    });
    layout->addWidget(more, 0, Qt::AlignVCenter);
    into->addWidget(line);
}

}  // namespace ludoris::desktop
