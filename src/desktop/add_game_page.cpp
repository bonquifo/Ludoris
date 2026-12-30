#include "add_game_page.h"

#include "application/game_identity.h"

#include "application/open_programs.h"
#include "capture/desktop_windows.h"
#include "capture/process_watcher.h"

#include "inspection/inspection_service.h"
#include "platform/text.h"
#include "storage/profile_service.h"
#include "theme.h"
#include "widgets.h"

#include <QButtonGroup>
#include <QDir>
#include <QDragEnterEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QHBoxLayout>
#include <QMenu>
#include <QMimeData>
#include <QProgressBar>
#include <QRadioButton>
#include <QScrollArea>
#include <QVBoxLayout>

namespace ludoris::desktop {

struct AddGamePage::Outcome {
    std::optional<Error> error;
    storage::AddGameResult added;
    bool inspectionCanceled = false;
    std::optional<Error> inspectionError;
};

AddGamePage::AddGamePage(AppController& controller, QWidget* parent) : QWidget(parent), controller_(controller) {
    setObjectName("page");
    setAcceptDrops(true);
    // Scrolls when the window is too short, so this page never makes the window taller than the screen.
    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    auto* view = new QScrollArea;
    view->setWidgetResizable(true);
    view->setFrameShape(QFrame::NoFrame);
    auto* content = new QWidget;
    content->setObjectName("page");
    view->setWidget(content);
    outer->addWidget(view);
    auto* page = new QVBoxLayout(content);
    page->setContentsMargins(32, 27, 32, 24);
    page->setSpacing(22);

    auto* heading = new QHBoxLayout;
    auto* titles = new QVBoxLayout;
    titles->setSpacing(2);
    titles->addWidget(makeLabel(tr("Add a game"), "h1"));
    titles->addWidget(makeLabel(tr("Choose an executable or installation folder on this PC."), "secondary"));
    heading->addLayout(titles);
    heading->addStretch();
    auto* back = makeButton(tr("Back to games"), "link", "back");
    connect(back, &QPushButton::clicked, this, &AddGamePage::cancel);
    heading->addWidget(back, 0, Qt::AlignVCenter);
    page->addLayout(heading);

    auto* columns = new QHBoxLayout;
    columns->setSpacing(18);

    auto* left = makePanel();
    auto* form = new QVBoxLayout(left);
    form->setContentsMargins(23, 21, 23, 21);
    form->setSpacing(12);

    auto* drop = new QFrame;
    drop->setObjectName("dropZone");
    auto* zone = new QVBoxLayout(drop);
    zone->setContentsMargins(16, 12, 16, 12);
    zone->setSpacing(6);
    zone->addWidget(makeIcon("folder", theme::kLime, 41), 0, Qt::AlignHCenter);
    auto* dropTitle = makeLabel(tr("Drop a game file or folder here"), "h2");
    dropTitle->setAlignment(Qt::AlignCenter);
    zone->addWidget(dropTitle);
    auto* browse = new QHBoxLayout;
    browse->addStretch();
    file_ = makeButton(tr("Choose file\xE2\x80\xA6"), {}, "file");
    folder_ = makeButton(tr("Choose folder\xE2\x80\xA6"), {}, "folder");
    browse->addWidget(file_);
    browse->addWidget(folder_);
    browse->addStretch();
    zone->addSpacing(8);
    zone->addLayout(browse);
    // On its own row: three side by side would squeeze the panel beside this one in the smallest window.
    running_ = makeButton(tr("Running programs\xE2\x80\xA6"), {}, "scan");
    zone->addWidget(running_, 0, Qt::AlignHCenter);
    form->addWidget(drop);

    selection_ = new QWidget;
    auto* chosen = new QVBoxLayout(selection_);
    chosen->setContentsMargins(0, 4, 0, 0);
    chosen->setSpacing(2);
    chosen->addWidget(makeLabel(tr("SELECTED"), "eyebrow"));
    selectedName_ = makeLabel({}, "h3", true);
    selectedFolder_ = makeLabel({}, "note", true);
    chosen->addWidget(selectedName_);
    chosen->addWidget(selectedFolder_);
    form->addWidget(selection_);

    candidates_ = new QWidget;
    auto* found = new QVBoxLayout(candidates_);
    found->setContentsMargins(0, 0, 0, 0);
    found->addWidget(makeLabel(tr("Several programs are in this folder. Which one is the game?"), "secondary", true));
    auto* scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setMaximumHeight(150);
    auto* holder = new QWidget;
    holder->setObjectName("page");
    candidateList_ = new QVBoxLayout(holder);
    candidateList_->setContentsMargins(4, 4, 4, 4);
    scroll->setWidget(holder);
    found->addWidget(scroll);
    choice_ = new QButtonGroup(this);
    form->addWidget(candidates_);

    auto* consent = new QHBoxLayout;
    auto* consentText = new QVBoxLayout;
    consentText->setSpacing(2);
    consentText->addWidget(makeLabel(tr("Remember this path"), "h3"));
    consentText->addWidget(makeLabel(tr("Reopen this profile after restarting Ludoris."), "secondary", true));
    consent->addLayout(consentText, 1);
    remember_ = new ToggleSwitch(tr("Remember this path"));
    remember_->setChecked(true);
    consent->addWidget(remember_, 0, Qt::AlignVCenter);
    form->addLayout(consent);
    form->addStretch();

    status_ = makeLabel({}, "secondary", true);
    form->addWidget(status_);
    progress_ = new QProgressBar;
    progress_->setTextVisible(false);
    progress_->setAccessibleName(tr("Inspection progress"));
    form->addWidget(progress_);
    error_ = makeLabel({}, "error", true);
    form->addWidget(error_);
    form->addWidget(makeRule());

    auto* actions = new QHBoxLayout;
    cancel_ = makeButton(tr("Cancel"));
    inspect_ = makeButton(tr("Inspect game files"), "primary", "scan");
    actions->addWidget(cancel_);
    actions->addStretch();
    actions->addWidget(inspect_);
    form->addLayout(actions);
    columns->addWidget(left, 155);

    auto* right = new QVBoxLayout;
    right->setSpacing(17);
    auto* boundary = makePanel();
    auto* facts = new QVBoxLayout(boundary);
    facts->setContentsMargins(23, 21, 23, 21);
    facts->setSpacing(12);
    auto* title = new QHBoxLayout;
    title->setSpacing(12);
    title->addWidget(makeIcon("shield", theme::kLime, 22));
    title->addWidget(makeLabel(tr("Read-only inspection"), "h2"));
    title->addStretch();
    facts->addLayout(title);
    facts->addWidget(makeLabel(tr("Ludoris reads the files you choose and leaves the installation unchanged."), "secondary", true));
    facts->addWidget(makeRule());
    for (const QString& promise : {tr("No game launch"), tr("No process attachment"), tr("No library-wide scans"),
                                   tr("No file uploads")}) {
        auto* line = new QHBoxLayout;
        line->setSpacing(12);
        line->addWidget(makeIcon("check", theme::kLime, 22));
        line->addWidget(makeLabel(promise));
        line->addStretch();
        facts->addLayout(line);
    }
    right->addWidget(boundary);
    auto* limited = makePanel();
    auto* note = new QVBoxLayout(limited);
    note->setContentsMargins(23, 21, 23, 21);
    note->addWidget(makeLabel(tr("Protected or inaccessible files"), "h3"));
    note->addWidget(makeLabel(tr("Ludoris skips what it cannot read and keeps the profile. Unsupported details stay unavailable."),
                              "secondary", true));
    right->addWidget(limited);
    right->addStretch();
    columns->addLayout(right, 100);
    page->addLayout(columns, 1);

    connect(file_, &QPushButton::clicked, this, [this] {
        const QString chosenFile = QFileDialog::getOpenFileName(window(), tr("Choose the game\xE2\x80\x99s program"), {},
                                                                tr("Programs (*.exe)"));
        if (!chosenFile.isEmpty()) selectPath(chosenFile);
    });
    connect(folder_, &QPushButton::clicked, this, [this] {
        const QString chosenFolder = QFileDialog::getExistingDirectory(window(), tr("Choose the game\xE2\x80\x99s folder"));
        if (!chosenFolder.isEmpty()) selectPath(chosenFolder);
    });
    connect(running_, &QPushButton::clicked, this, &AddGamePage::chooseRunning);
    connect(cancel_, &QPushButton::clicked, this, &AddGamePage::cancel);
    connect(inspect_, &QPushButton::clicked, this, &AddGamePage::start);
    reset();
}

AddGamePage::~AddGamePage() { operation_.request_stop(); }

void AddGamePage::reset() {
    if (busy_) return;
    path_.clear();
    clearLayout(candidateList_);
    for (auto* button : choice_->buttons()) choice_->removeButton(button);
    selection_->hide();
    candidates_->hide();
    remember_->setChecked(true);
    status_->clear();
    error_->clear();
    error_->hide();
    setBusy(false);
    file_->setFocus();
}

void AddGamePage::selectPath(const QString& path) {
    if (busy_) return;
    reset();
    path_ = QDir::toNativeSeparators(path);
    const QFileInfo info(path);
    selectedName_->setText(info.fileName().isEmpty() ? path_ : info.fileName());
    selectedFolder_->setText(QDir::toNativeSeparators(info.absolutePath()));
    selection_->show();
    setBusy(false);
    inspect_->setFocus();
}

void AddGamePage::setBusy(bool busy) {
    busy_ = busy;
    file_->setEnabled(!busy);
    folder_->setEnabled(!busy);
    running_->setEnabled(!busy);
    remember_->setEnabled(!busy);
    candidates_->setEnabled(!busy);
    inspect_->setEnabled(!busy && !path_.isEmpty());
    progress_->setVisible(busy);
    status_->setVisible(!status_->text().isEmpty());
}

void AddGamePage::chooseRunning() {
    // Looked up now, at the player's request, and forgotten when the menu closes.
    const auto windows = capture::makeSystemDesktopWindows();
    const auto processes = capture::makeSystemProcessApi();
    const auto programs = application::openPrograms(*windows, *processes, application::systemProgramFilter());
    QMenu menu(this);
    menu.setToolTipsVisible(true);
    if (programs.empty()) menu.addAction(tr("No running program with a window was found."))->setEnabled(false);
    for (const auto& program : programs) {
        const QString file = QString::fromStdWString(program.program.filename().wstring());
        const QString title = QString::fromStdString(program.title);
        QString label = title.isEmpty() || title == file ? file
                                                         : tr("%1  \xE2\x80\x94  %2").arg(menu.fontMetrics().elidedText(title, Qt::ElideRight, 360), file);
        label.replace('&', QStringLiteral("&&"));   // not a keyboard shortcut
        const QString path = QString::fromStdWString(program.program.wstring());
        auto* action = menu.addAction(label, this, [this, path] { selectPath(path); });
        action->setToolTip(path);
    }
    menu.exec(running_->mapToGlobal(QPoint(0, running_->height())));
}

void AddGamePage::showError(const QString& message) {
    error_->setText(message);
    error_->show();
}

void AddGamePage::cancel() {
    if (busy_) {
        operation_.request_stop();
        status_->setText(tr("Canceling\xE2\x80\xA6"));
        status_->show();
        return;
    }
    emit canceled();
}

void AddGamePage::start() {
    if (busy_ || path_.isEmpty()) return;
    storage::AddGameRequest request;
    request.path = std::filesystem::path(path_.toStdWString());
    request.consentToSavePath = remember_->isChecked();
    if (auto* picked = choice_->checkedButton())
        request.exe = std::filesystem::path(picked->property("path").toString().toStdWString());
    else if (candidates_->isVisible())
        return showError(tr("Choose which program is the game."));
    error_->hide();
    operation_ = std::stop_source();
    status_->setText(tr("Reading the files you chose\xE2\x80\xA6"));
    progress_->setRange(0, 0);
    setBusy(true);

    storage::Store* store = &controller_.store();
    controller_.run(
        [this, store, request, stop = operation_.get_token()] {
            Outcome outcome;
            storage::ProfileService profiles(*store);
            auto added = profiles.add(request, stop);
            if (!added) {
                outcome.error = added.error();
                return outcome;
            }
            outcome.added = std::move(added.value());
            if (!outcome.added.profile) return outcome;   // the player has to pick the program first

            inspection::InspectionService inspector(*store);
            inspection::InspectOptions options;
            // Without consent the path is not stored, so hand it to the inspection for this once.
            if (!request.consentToSavePath) options.pathOverride = request.exe.value_or(request.path);
            auto last = std::make_shared<int>(-1);
            options.onHashProgress = [this, last](std::uint64_t done, std::uint64_t total) {
                const int percent = total ? static_cast<int>(done * 100 / total) : 0;
                if (percent == *last) return;
                *last = percent;
                QMetaObject::invokeMethod(
                    this,
                    [this, percent] {
                        if (!busy_) return;
                        progress_->setRange(0, 100);
                        progress_->setValue(percent);
                    },
                    Qt::QueuedConnection);
            };
            (void)application::identifyProfile(*store, outcome.added.profile->id, application::systemIdentitySources(),
                                               request.exe.value_or(request.path));
            if (const auto updated = profiles.get(outcome.added.profile->id)) outcome.added.profile = updated.value().profile;
            auto inspected = inspector.inspect(outcome.added.profile->id, options, stop);
            outcome.inspectionCanceled = stop.stop_requested();
            if (!inspected && !outcome.inspectionCanceled) outcome.inspectionError = inspected.error();
            return outcome;
        },
        [this](Outcome outcome) { apply(outcome); });
}

void AddGamePage::apply(const Outcome& outcome) {
    status_->clear();
    setBusy(false);
    if (outcome.error) {
        if (outcome.error->code == ErrorCode::Canceled) {
            status_->setText(tr("Canceled. Nothing was added."));
            status_->show();
            return;
        }
        QString message = QString::fromStdString(outcome.error->userMessage);
        if (!outcome.error->remediation.empty()) message += " " + QString::fromStdString(outcome.error->remediation);
        return showError(message);
    }
    if (!outcome.added.profile) {
        clearLayout(candidateList_);
        for (auto* button : choice_->buttons()) choice_->removeButton(button);
        for (const auto& candidate : outcome.added.candidates) {
            const QString path = QString::fromStdString(candidate.path);
            QString label = QDir(path_).relativeFilePath(path);
            if (candidate.likelyNotGame) label += tr("  (probably not the game: %1)").arg(QString::fromStdString(candidate.reason));
            auto* option = new QRadioButton(label);
            option->setProperty("path", path);
            choice_->addButton(option);
            candidateList_->addWidget(option);
        }
        candidateList_->addStretch();
        candidates_->show();
        if (outcome.added.candidates.empty()) showError(tr("No program was found in that folder."));
        else if (outcome.added.truncated) showError(tr("The folder is very large; not every program in it is listed."));
        return;
    }
    if (outcome.inspectionError)
        return showError(tr("The game was added, but its files could not be inspected: %1")
                             .arg(QString::fromStdString(outcome.inspectionError->userMessage)));
    const GameId id = outcome.added.profile->id;
    reset();
    emit finished(id);
}

void AddGamePage::dragEnterEvent(QDragEnterEvent* event) {
    if (!busy_ && event->mimeData()->urls().size() == 1 && event->mimeData()->urls().first().isLocalFile())
        event->acceptProposedAction();
}

void AddGamePage::dropEvent(QDropEvent* event) {
    selectPath(event->mimeData()->urls().first().toLocalFile());
    event->acceptProposedAction();
}

}  // namespace ludoris::desktop
