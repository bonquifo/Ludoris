#include "game_page.h"

#include "application/format.h"
#include "application/sessions.h"
#include "estimate_pages.h"
#include "game_settings_tab.h"
#include "how_pages.h"
#include "library_delegates.h"
#include "overview_page.h"
#include "performance_pages.h"
#include "platform/text.h"
#include "profile_pages.h"
#include "storage/profile_service.h"
#include "storage/repositories.h"
#include "theme.h"
#include "widgets.h"

#include <QButtonGroup>
#include <QFileDialog>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>
#include <QShortcut>
#include <QStackedWidget>
#include <QVBoxLayout>

namespace ludoris::desktop {

namespace {

class Cover : public QWidget {
public:
    explicit Cover(const std::optional<application::GameHeader>& header) : header_(header) { setFixedSize(78, 90); }

protected:
    void paintEvent(QPaintEvent*) override {
        if (!header_) return;
        QPainter painter(this);
        paintCover(painter, rect(), header_->card, 8);
    }

private:
    const std::optional<application::GameHeader>& header_;
};

const char* const kTabNames[] = {QT_TRANSLATE_NOOP("ludoris::desktop::GamePage", "Overview"),
                                 QT_TRANSLATE_NOOP("ludoris::desktop::GamePage", "Sessions"),
                                 QT_TRANSLATE_NOOP("ludoris::desktop::GamePage", "Estimates"),
                                 QT_TRANSLATE_NOOP("ludoris::desktop::GamePage", "How it works"),
                                 QT_TRANSLATE_NOOP("ludoris::desktop::GamePage", "Files and code"),
                                 QT_TRANSLATE_NOOP("ludoris::desktop::GamePage", "Settings")};

}  // namespace

GamePage::GamePage(AppController& controller, QWidget* parent) : QWidget(parent), controller_(controller) {
    setObjectName("page");
    setAttribute(Qt::WA_StyledBackground);
    auto* page = new QVBoxLayout(this);
    page->setContentsMargins(32, 16, 32, 0);
    page->setSpacing(10);

    auto* back = makeButton(tr("My games"), "link", "back");
    back->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Maximum);
    connect(back, &QPushButton::clicked, this, &GamePage::libraryRequested);
    page->addWidget(back);

    auto* header = new QHBoxLayout;
    header->setSpacing(16);
    cover_ = new Cover(header_);
    header->addWidget(cover_);
    auto* names = new QVBoxLayout;
    names->setSpacing(8);
    title_ = new ElidedLabel({}, "h1");
    names->addWidget(title_);
    auto* chips = new QHBoxLayout;
    chips->setSpacing(8);
    launcher_ = makeTag({});
    status_ = makeTag({});
    protection_ = makeTag({});
    chips->addWidget(launcher_);
    chips->addWidget(status_);
    chips->addWidget(protection_);
    chips->addStretch();
    names->addLayout(chips);
    header->addLayout(names, 1);
    auto* record = makeButton(tr("Record"), "primary", "ring");
    connect(record, &QPushButton::clicked, this, [this] {
        Destination d;
        d.screen = Screen::Capture;
        d.game = game_;
        emit navigate(d);
    });
    header->addWidget(record, 0, Qt::AlignVCenter);
    auto* before = makeButton(tr("Before you play"), {}, "arrow");
    connect(before, &QPushButton::clicked, this, [this] {
        if (game_) showEstimate(*game_, std::nullopt);
    });
    header->addWidget(before, 0, Qt::AlignVCenter);
    more_ = makeButton(QStringLiteral("\u22EF"), {});
    more_->setAccessibleName(tr("More actions for this game"));
    more_->setToolTip(tr("More actions"));
    connect(more_, &QPushButton::clicked, this, &GamePage::showMenu);
    header->addWidget(more_, 0, Qt::AlignVCenter);
    gameActions_ = {record, before, more_};
    page->addLayout(header);

    notice_ = makeLabel({}, "secondary", true);
    notice_->hide();
    page->addWidget(notice_);

    auto* row = new QHBoxLayout;
    row->setSpacing(18);
    tabs_ = new QButtonGroup(this);
    for (int i = 0; i < 6; ++i) {
        auto* button = makeButton(tr(kTabNames[i]), "tab");
        button->setCheckable(true);
        tabs_->addButton(button, i);
        row->addWidget(button);
    }
    row->addStretch();
    page->addLayout(row);
    page->addWidget(makeRule());
    connect(tabs_, &QButtonGroup::idClicked, this, [this](int id) { selectTab(static_cast<GameTab>(id)); });

    stack_ = new QStackedWidget;
    page->addWidget(stack_, 1);

    overview_ = new OverviewPage(controller_);
    stack_->addWidget(overview_);

    sessionsTab_ = new QWidget;
    auto* sessions = new QVBoxLayout(sessionsTab_);
    sessions->setContentsMargins(0, 0, 0, 0);
    sessions->setSpacing(10);
    trail_ = new QWidget;
    trailRow_ = new QHBoxLayout(trail_);
    trailRow_->setContentsMargins(0, 0, 0, 0);
    trailRow_->setSpacing(8);
    sessions->addWidget(trail_);
    sessions_ = new QStackedWidget;
    history_ = new HistoryPage(controller_);
    report_ = new ReportPage(controller_);
    trace_ = new TracePage(controller_);
    findings_ = new FindingsPage(controller_);
    retest_ = new RetestPage(controller_);
    for (Page* view : std::initializer_list<Page*>{history_, report_, trace_, findings_, retest_}) sessions_->addWidget(view);
    sessions->addWidget(sessions_, 1);
    stack_->addWidget(sessionsTab_);

    auto* estimatesTab = new QWidget;
    auto* estimates = new QVBoxLayout(estimatesTab);
    estimates->setContentsMargins(0, 0, 0, 0);
    estimates->setSpacing(10);
    auto* segmented = new QFrame;
    segmented->setObjectName("segmented");
    segmented->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Maximum);
    auto* choices = new QHBoxLayout(segmented);
    choices->setContentsMargins(3, 3, 3, 3);
    choices->setSpacing(2);
    beforeButton_ = makeButton(tr("Before you play"), "segment");
    compareButton_ = makeButton(tr("Compare builds"), "segment");
    auto* pair = new QButtonGroup(estimatesTab);
    for (auto* button : {beforeButton_, compareButton_}) {
        button->setCheckable(true);
        pair->addButton(button);
        choices->addWidget(button);
    }
    connect(beforeButton_, &QPushButton::clicked, this, [this] {
        if (game_) showEstimate(*game_, std::nullopt);
    });
    connect(compareButton_, &QPushButton::clicked, this, [this] {
        if (game_) showCompare(*game_);
    });
    estimates->addWidget(segmented);
    estimates_ = new QStackedWidget;
    estimate_ = new EstimatePage(controller_);
    compare_ = new ComparePage(controller_);
    estimates_->addWidget(estimate_);
    estimates_->addWidget(compare_);
    estimates->addWidget(estimates_, 1);
    stack_->addWidget(estimatesTab);

    howItWorks_ = new HowItWorksPage(controller_);
    howItWorks_->setEmbedded(true);
    stack_->addWidget(howItWorks_);

    files_ = new QStackedWidget;
    profile_ = new ProfilePage(controller_);
    profile_->setEmbedded(true);
    structure_ = new StructurePage;
    structure_->setEmbedded(true);
    files_->addWidget(profile_);
    files_->addWidget(structure_);
    stack_->addWidget(files_);

    settings_ = new SettingsTabPage(controller_);
    stack_->addWidget(settings_);

    for (Page* view : std::initializer_list<Page*>{overview_, history_, report_, trace_, findings_, retest_, estimate_,
                                                   compare_, settings_}) {
        view->setEmbedded(true);
        connect(view, &Page::navigate, this, &GamePage::navigate);
    }

    connect(profile_, &ProfilePage::libraryChanged, this, [this] {
        reloadHeader();
        emit libraryChanged();
    });
    connect(profile_, &ProfilePage::libraryRequested, this, &GamePage::libraryRequested);
    connect(profile_, &ProfilePage::structureRequested, this, &GamePage::showStructure);
    connect(profile_, &ProfilePage::howItWorksRequested, this, &GamePage::showHowItWorks);
    connect(profile_, &ProfilePage::estimateRequested, this, [this] {
        if (game_) showEstimate(*game_, std::nullopt);
    });
    connect(profile_, &ProfilePage::captureRequested, this, [this] {
        Destination d;
        d.screen = Screen::Capture;
        d.game = game_;
        emit navigate(d);
    });
    connect(profile_, &ProfilePage::hardwareRequested, this, [this] {
        Destination d;
        d.screen = Screen::Hardware;
        d.game = game_;
        emit navigate(d);
    });
    connect(profile_, &ProfilePage::toolsRequested, this, [this] {
        Destination d;
        d.screen = Screen::Preferences;
        emit navigate(d);
    });
    connect(profile_, &ProfilePage::loaded, structure_, &StructurePage::show);
    connect(structure_, &StructurePage::backRequested, this, &GamePage::showFiles);
    connect(howItWorks_, &HowItWorksPage::captureRequested, this, [this] {
        Destination d;
        d.screen = Screen::Capture;
        d.game = game_;
        emit navigate(d);
    });
    connect(settings_, &SettingsTabPage::changed, this, [this] {
        reloadHeader();
        emit libraryChanged();
    });
    connect(settings_, &SettingsTabPage::locateRequested, this, &GamePage::locateProgram);
    connect(settings_, &SettingsTabPage::artworkRequested, this, &GamePage::chooseArtwork);
    connect(settings_, &SettingsTabPage::artworkRemovalRequested, this, &GamePage::removeArtwork);
    connect(settings_, &SettingsTabPage::renameRequested, this, &GamePage::rename);

    const auto shortcut = [this](const QKeySequence& keys, auto action) {
        auto* s = new QShortcut(keys, this);
        s->setContext(Qt::WidgetWithChildrenShortcut);
        connect(s, &QShortcut::activated, this, action);
    };
    shortcut(Qt::Key_Escape, [this] { emit libraryRequested(); });
    shortcut(Qt::Key_Back, [this] { emit libraryRequested(); });
    const auto step = [this](int by) {
        const int next = (tabs_->checkedId() + by + 6) % 6;
        selectTab(static_cast<GameTab>(next));
        if (auto* button = tabs_->button(next)) button->setFocus(Qt::TabFocusReason);
    };
    shortcut(Qt::CTRL | Qt::Key_Tab, [step] { step(1); });
    shortcut(Qt::CTRL | Qt::SHIFT | Qt::Key_Tab, [step] { step(-1); });
}

GameTab GamePage::tab() const { return static_cast<GameTab>(std::max(0, tabs_->checkedId())); }

QString GamePage::crumb() const {
    QString out = header_ ? qs(header_->card.name) : tr("Game");
    if (tab() != GameTab::Overview) out += QStringLiteral(" / ") + tr(kTabNames[static_cast<int>(tab())]);
    if (tab() == GameTab::Sessions && !sessionView_.isEmpty()) out += QStringLiteral(" / ") + sessionView_;
    return out;
}

void GamePage::setGame(const GameId& game) {
    if (game_ && *game_ == game) {
        reloadHeader();
        return;
    }
    game_ = game;
    header_.reset();
    notice_->hide();
    shownSession_.reset();
    sessionView_.clear();
    reloadHeader();
    checkProgramFile();
}

void GamePage::reloadHeader() {
    if (!game_) return;
    const auto header = application::loadGameHeader(controller_.store(), *game_, application::systemNow());
    if (!header) {
        fail(qs(header.error().userMessage));
        return;
    }
    header_ = header.value();
    const auto& card = header_->card;
    title_->setText(qs(card.name));
    title_->setToolTip(qs(card.name));
    launcher_->setText(qs(card.launcherText));
    status_->setText(QString::fromLatin1(application::statusText(card.status)));
    status_->setProperty("tone", card.status == application::CardStatus::ReportReady ? "good"
                                 : card.status == application::CardStatus::Missing ? "warn" : "");
    protection_->setText(qs(header_->protectionChip));
    protection_->setProperty("tone", header_->careful ? "warn" : "");
    for (auto* tag : {status_, protection_}) {
        tag->style()->unpolish(tag);
        tag->style()->polish(tag);
    }
    for (auto* action : std::as_const(gameActions_)) action->setVisible(card.status != application::CardStatus::Archived);
    cover_->update();
    emit crumbChanged();
}

void GamePage::open(const GameId& game, GameTab tab) {
    setGame(game);
    if (tab == GameTab::Sessions) {
        sessionView_.clear();
        shownSession_.reset();
    }
    if (tab == GameTab::Files) files_->setCurrentWidget(profile_);
    selectTab(tab);
}

void GamePage::selectTab(GameTab tab) {
    if (auto* button = tabs_->button(static_cast<int>(tab))) button->setChecked(true);
    refreshTab();
    emit crumbChanged();
}

// Each tab loads when it is shown, so that it describes the game as it is now.
void GamePage::refreshTab() {
    if (!game_) return;
    switch (tab()) {
        case GameTab::Overview:
            stack_->setCurrentWidget(overview_);
            overview_->open(*game_);
            break;
        case GameTab::Sessions:
            stack_->setCurrentWidget(sessionsTab_);
            if (sessionView_.isEmpty()) {
                trail_->hide();
                sessions_->setCurrentWidget(history_);
                history_->open(game_);
            }
            break;
        case GameTab::Estimates:
            stack_->setCurrentWidget(estimates_->parentWidget());
            if (estimates_->currentWidget() == compare_) {
                compareButton_->setChecked(true);
                compare_->open(game_);
            } else {
                beforeButton_->setChecked(true);
                estimate_->open(game_);
            }
            break;
        case GameTab::HowItWorks:
            stack_->setCurrentWidget(howItWorks_);
            howItWorks_->setGame(game_);
            break;
        case GameTab::Files:
            stack_->setCurrentWidget(files_);
            profile_->setGame(game_);
            break;
        case GameTab::Settings:
            stack_->setCurrentWidget(settings_);
            settings_->open(*game_);
            break;
    }
}

void GamePage::showEstimate(const GameId& game, const std::optional<TestConditions>& conditions) {
    setGame(game);
    tabs_->button(static_cast<int>(GameTab::Estimates))->setChecked(true);
    stack_->setCurrentWidget(estimates_->parentWidget());
    estimates_->setCurrentWidget(estimate_);
    beforeButton_->setChecked(true);
    estimate_->open(game_, conditions);
    emit crumbChanged();
}

void GamePage::showCompare(const GameId& game) {
    setGame(game);
    estimates_->setCurrentWidget(compare_);
    selectTab(GameTab::Estimates);
}

void GamePage::showSessionView(QWidget* view, const QString& name, const std::optional<SessionId>& session) {
    shownSession_ = session;
    sessionView_ = name;
    tabs_->button(static_cast<int>(GameTab::Sessions))->setChecked(true);
    stack_->setCurrentWidget(sessionsTab_);
    sessions_->setCurrentWidget(view);

    // "Sessions › Today · 4K › Trace"
    clearLayout(trailRow_);
    auto* all = makeButton(tr("Sessions"), "link");
    connect(all, &QPushButton::clicked, this, [this] { open(*game_, GameTab::Sessions); });
    trailRow_->addWidget(all);
    if (session) {
        auto guard = controller_.store().lock();
        if (const auto row = storage::sessions::get(guard.db(), *session)) {
            const auto now = application::systemNow();
            const auto& s = row.value();
            const QString when = s.startUtc ? qs(application::day(*s.startUtc, now.utc, now.offsetMinutes)) : QString();
            const QString run = qs(application::runTitle(application::storedConditions(s.conditions), s.label));
            const QString label = when.isEmpty() ? run : when + QStringLiteral(" \u00B7 ") + run;
            trailRow_->addWidget(makeLabel(QStringLiteral("\u203A"), "secondary"));
            auto* report = makeButton(label, "link");
            report->setAccessibleName(tr("Report of %1").arg(label));
            connect(report, &QPushButton::clicked, this, [this, id = *session] { showReport(*game_, id); });
            trailRow_->addWidget(report);
        }
    }
    trailRow_->addWidget(makeLabel(QStringLiteral("\u203A"), "secondary"));
    trailRow_->addWidget(makeLabel(name, "secondary"));
    trailRow_->addStretch();
    trail_->show();
    emit crumbChanged();
}

void GamePage::showReport(const GameId& game, const SessionId& session, const std::optional<std::string>& rule) {
    setGame(game);
    report_->open(session, rule);
    showSessionView(report_, tr("Report"), session);
}

void GamePage::showTrace(const GameId& game, const SessionId& session, std::optional<double> seconds) {
    setGame(game);
    trace_->open(session, seconds);
    showSessionView(trace_, tr("Trace"), session);
}

void GamePage::showFindings(const GameId& game, const SessionId& session) {
    setGame(game);
    findings_->open(session);
    showSessionView(findings_, tr("Findings"), session);
}

void GamePage::showRetest(const GameId& game, const std::optional<SessionId>& baseline, const std::optional<SessionId>& candidate) {
    setGame(game);
    retest_->open(baseline, candidate);
    showSessionView(retest_, tr("Retest"), baseline);
}

void GamePage::showFiles() {
    files_->setCurrentWidget(profile_);
    selectTab(GameTab::Files);
}

void GamePage::showStructure() {
    files_->setCurrentWidget(structure_);
    tabs_->button(static_cast<int>(GameTab::Files))->setChecked(true);
    stack_->setCurrentWidget(files_);
    emit crumbChanged();
}

void GamePage::showHowItWorks() { selectTab(GameTab::HowItWorks); }

void GamePage::showMenu() {
    if (!header_) return;
    const auto settings = application::loadGameSettingsTab(controller_.store(), *game_);
    QMenu menu;
    menu.addAction(tr("Locate program\xE2\x80\xA6"), this, &GamePage::locateProgram);
    menu.addAction(tr("Choose artwork\xE2\x80\xA6"), this, &GamePage::chooseArtwork);
    if (settings && settings.value().hasArtwork) menu.addAction(tr("Remove picture"), this, &GamePage::removeArtwork);
    menu.addAction(tr("Rename\xE2\x80\xA6"), this, &GamePage::rename);
    if (settings) {
        auto* launchers = menu.addMenu(tr("Change launcher"));
        for (const auto& [id, label] : settings.value().launchers) {
            auto* action = launchers->addAction(qs(label), this, [this, id = id] {
                const auto saved = application::chooseLauncher(controller_.store(), *game_, id);
                if (!saved) return fail(qs(saved.error().userMessage));
                reloadHeader();
                refreshTab();
                emit libraryChanged();
            });
            action->setCheckable(true);
            action->setChecked(settings.value().launcher == id);
        }
    }
    menu.addSeparator();
    menu.addAction(tr("Remove from library\xE2\x80\xA6"), this, &GamePage::removeGame);
    menu.exec(more_->mapToGlobal(QPoint(0, more_->height())));
}

void GamePage::fail(const QString& message) {
    notice_->setText(message);
    notice_->show();
}

// Looks only at the saved program file itself, so a game that was moved or uninstalled says so here.
void GamePage::checkProgramFile() {
    if (!game_ || !header_) return;
    storage::ProfileService profiles(controller_.store());
    const auto file = profiles.validate(*game_);
    if (!file) return;   // the file could not be examined: keep what is already known
    const bool shownMissing = header_->card.status == application::CardStatus::Missing;
    if ((file.value().status == FileCheck::Missing) != shownMissing) {
        reloadHeader();
        emit libraryChanged();
    }
}

void GamePage::locateProgram() {
    const QString file = QFileDialog::getOpenFileName(window(), tr("Locate the game\xE2\x80\x99s program"), {},
                                                      tr("Programs (*.exe)"));
    if (file.isEmpty()) return;
    storage::ProfileService profiles(controller_.store());
    QGuiApplication::setOverrideCursor(Qt::WaitCursor);   // comparing builds may hash the file
    const auto result = profiles.relocate(*game_, std::filesystem::path(file.toStdWString()), false);
    QGuiApplication::restoreOverrideCursor();
    if (!result) return fail(qs(result.error().userMessage));
    notice_->setText(result.value().buildChanged
                         ? tr("Location updated. This is a different build from the one inspected earlier: inspect it again "
                              "before comparing results.")
                         : tr("Location updated."));
    notice_->show();
    reloadHeader();
    refreshTab();
    emit libraryChanged();
}

void GamePage::chooseArtwork() {
    const QString file = QFileDialog::getOpenFileName(window(), tr("Choose artwork for this game"), {},
                                                      tr("Images (*.png *.jpg *.jpeg)"));
    if (file.isEmpty()) return;
    storage::ProfileService profiles(controller_.store());
    const auto result = profiles.setArtwork(*game_, std::filesystem::path(file.toStdWString()));
    if (!result) return fail(qs(result.error().userMessage));
    reloadHeader();
    refreshTab();
    emit libraryChanged();
}

void GamePage::removeArtwork() {
    storage::ProfileService profiles(controller_.store());
    const auto result = profiles.clearArtwork(*game_);
    if (!result) return fail(qs(result.error().userMessage));
    reloadHeader();
    refreshTab();
    emit libraryChanged();
}

void GamePage::rename() {
    if (!header_) return;
    bool accepted = false;
    const QString name = QInputDialog::getText(window(), tr("Rename"), tr("The game\xE2\x80\x99s name"), QLineEdit::Normal,
                                               qs(header_->card.name), &accepted);
    if (!accepted || name.trimmed().isEmpty()) return;
    storage::ProfileService profiles(controller_.store());
    const auto result = profiles.rename(*game_, name.trimmed().toStdString());
    if (!result) return fail(qs(result.error().userMessage));
    reloadHeader();
    refreshTab();
    emit libraryChanged();
}

void GamePage::removeGame() {
    if (!header_) return;
    const bool reports = header_->card.reportCount > 0;
    QMessageBox box(window());
    box.setWindowTitle(tr("Remove from library"));
    box.setText(tr("Remove %1 from your library?").arg(qs(header_->card.name)));
    box.setInformativeText(tr("The game itself is not touched. Recorded reports can be kept, or deleted with the profile."));
    box.setTextFormat(Qt::PlainText);
    auto* keep = box.addButton(reports ? tr("Remove, keep reports") : tr("Remove"), QMessageBox::AcceptRole);
    QPushButton* all = reports ? box.addButton(tr("Delete profile and reports"), QMessageBox::DestructiveRole) : nullptr;
    auto* cancel = box.addButton(QMessageBox::Cancel);
    box.setDefaultButton(cancel);
    box.exec();
    if (box.clickedButton() != keep && (!all || box.clickedButton() != all)) return;
    storage::ProfileService profiles(controller_.store());
    const auto result = profiles.remove(*game_, box.clickedButton() == keep ? Retention::KeepReports : Retention::DeleteAll);
    if (!result) return fail(qs(result.error().userMessage));
    game_.reset();
    header_.reset();
    emit libraryChanged();
    emit libraryRequested();
}

}  // namespace ludoris::desktop
