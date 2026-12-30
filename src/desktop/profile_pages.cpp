#include "profile_pages.h"

#include "application/format.h"
#include "inspection/inspection_service.h"
#include "platform/text.h"
#include "theme.h"
#include "widgets.h"

#include <QButtonGroup>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QScrollArea>
#include <QStackedWidget>
#include <QVBoxLayout>

namespace ludoris::desktop {

namespace {

QString text(const std::string& value) { return QString::fromStdString(value); }

QString tone(application::Certainty certainty) {
    return certainty == application::Certainty::Detected ? QStringLiteral("good") : QString();
}

// A heading with its subtitle on the left and the page's actions on the right.
QHBoxLayout* makeHeading(const QString& title, QLabel** titleLabel, QLabel** subtitle) {
    auto* heading = new QHBoxLayout;
    heading->setSpacing(12);
    auto* titles = new QVBoxLayout;
    titles->setSpacing(2);
    *titleLabel = makeLabel(title, "h1");
    titles->addWidget(*titleLabel);
    *subtitle = makeLabel({}, "secondary");
    titles->addWidget(*subtitle);
    heading->addLayout(titles, 1);
    return heading;
}

QWidget* makeScroll(QVBoxLayout** content) {
    auto* scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto* holder = new QWidget;
    holder->setObjectName("bare");
    *content = new QVBoxLayout(holder);
    (*content)->setContentsMargins(0, 0, 4, 0);
    (*content)->setSpacing(0);
    scroll->setWidget(holder);
    scroll->viewport()->setAutoFillBackground(false);
    holder->setAutoFillBackground(false);
    return scroll;
}

struct ProfileLoad {
    Result<application::GameProfileView> view;
    application::DeepAnalysis deep;
};

}  // namespace

SettingsNowPanel::SettingsNowPanel(AppController& controller, QWidget* parent) : QWidget(parent), controller_(controller) {
    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(8);
    outer->addWidget(makeScroll(&settings_), 1);
    error_ = makeLabel({}, "error", true);
    error_->hide();
    outer->addWidget(error_);
    auto* files = new QHBoxLayout;
    auto* choose = makeButton(tr("Choose settings file\xE2\x80\xA6"), "link", "file");
    connect(choose, &QPushButton::clicked, this, [this] { chooseSettingsFile(false); });
    files->addWidget(choose);
    forgetFile_ = makeButton(tr("Forget the chosen file"), "link");
    forgetFile_->hide();
    connect(forgetFile_, &QPushButton::clicked, this, [this] { chooseSettingsFile(true); });
    files->addWidget(forgetFile_);
    files->addStretch();
    outer->addLayout(files);
}

void SettingsNowPanel::setGame(const std::optional<GameId>& game) {
    if (game != game_) {
        clearLayout(settings_);
        error_->hide();
    }
    game_ = game;
    reload();
}

void SettingsNowPanel::reload() {
    const quint64 generation = ++generation_;
    if (!game_) return;
    AppController* controller = &controller_;
    controller_.run([controller, id = *game_] { return application::gameSettingsNow(controller->store(), id); },
                    [this, generation](Result<application::GameSettingsView> settings) {
                        if (generation == generation_) show(settings);
                    });
}

void SettingsNowPanel::show(const Result<application::GameSettingsView>& settings) {
    clearLayout(settings_);
    const bool found = settings && !settings.value().foundFile.empty();
    forgetFile_->setVisible(found || (settings && !settings.value().chosenFile.empty()));
    forgetFile_->setText(found ? tr("Stop reading the found file") : tr("Forget the chosen file"));
    if (!settings) {
        settings_->addWidget(makeLabel(text(settings.error().userMessage), "secondary", true));
        settings_->addStretch();
        return;
    }
    const auto& view = settings.value();
    for (const auto& conflict : view.conflicts) settings_->addWidget(makeLabel(text(conflict), {}, true));
    if (!view.chosenFile.empty())
        settings_->addWidget(makeLabel(tr("Also reading %1.").arg(text(view.chosenFile)), "note", true));
    if (!view.foundFile.empty())
        settings_->addWidget(makeLabel(tr("Found %1 in the game\xE2\x80\x99s settings folder.").arg(text(view.foundFile)), "note", true));
    std::string source;
    for (const auto& line : view.lines) {
        if (line.source != source) {
            source = line.source;
            settings_->addSpacing(6);
            settings_->addWidget(makeLabel(text(source), "eyebrow", true));
        }
        settings_->addWidget(makeLabel(text(line.name + ": " + line.value), "secondary", true));
    }
    if (view.lines.empty())
        settings_->addWidget(makeLabel(tr("No settings were found for this game. Choose its settings file if you know where it is."),
                                       "secondary", true));
    for (const auto& note : view.notes) settings_->addWidget(makeLabel(text(note), "note", true));
    settings_->addStretch();
}

void SettingsNowPanel::chooseSettingsFile(bool forget) {
    if (!game_) return;
    std::optional<std::filesystem::path> file;
    if (!forget) {
        const QString chosen = QFileDialog::getOpenFileName(window(), tr("Choose the game\xE2\x80\x99s settings file"), {},
                                                            tr("Settings files (*.ini *.cfg *.txt *.json *.xml);;All files (*)"));
        if (chosen.isEmpty()) return;
        file = std::filesystem::path(chosen.toStdWString());
    }
    AppController* controller = &controller_;
    controller_.run(
        [controller, id = *game_, file] {
            const auto saved = application::chooseSettingsFile(controller->store(), id, file);
            return saved ? std::string() : saved.error().userMessage;
        },
        [this](std::string error) {
            if (error.empty()) {
                error_->hide();
                reload();
            } else {
                error_->setText(text(error));
                error_->show();
            }
        });
}

ProfilePage::ProfilePage(AppController& controller, QWidget* parent) : QWidget(parent), controller_(controller) {
    setObjectName("page");
    auto* outer = new QVBoxLayout(this);
    outer_ = outer;
    outer->setContentsMargins(32, 27, 32, 24);
    stack_ = new QStackedWidget;
    outer->addWidget(stack_);

    noGame_ = makePanel();
    auto* empty = new QVBoxLayout(noGame_);
    empty->addStretch();
    auto* title = makeLabel(tr("No game chosen"), "h2");
    title->setAlignment(Qt::AlignCenter);
    empty->addWidget(title);
    auto* detail = makeLabel(tr("Choose a game in your library to see what its files show."), "secondary");
    detail->setAlignment(Qt::AlignCenter);
    empty->addWidget(detail);
    empty->addSpacing(10);
    auto* open = makeButton(tr("Open My games"));
    connect(open, &QPushButton::clicked, this, &ProfilePage::libraryRequested);
    empty->addWidget(open, 0, Qt::AlignHCenter);
    empty->addStretch();
    stack_->addWidget(noGame_);

    content_ = new QWidget;
    content_->setObjectName("page");
    auto* page = new QVBoxLayout(content_);
    page->setContentsMargins(0, 0, 0, 0);
    page->setSpacing(20);
    auto* heading = makeHeading(tr("Game profile"), &title_, &subtitle_);
    inspect_ = makeButton(tr("Inspect again"), {}, "scan");
    connect(inspect_, &QPushButton::clicked, this, [this] {
        if (busy_) operation_.request_stop();
        else inspect(false);
    });
    heading->addWidget(inspect_, 0, Qt::AlignVCenter);
    auto* check = makeButton(tr("Check my build"), "primary", "arrow");
    connect(check, &QPushButton::clicked, this, &ProfilePage::estimateRequested);
    heading->addWidget(check, 0, Qt::AlignVCenter);
    page->addLayout(heading);
    status_ = makeLabel({}, "secondary", true);
    page->addWidget(status_);

    auto* columns = new QHBoxLayout;
    columns->setSpacing(18);
    auto* left = makePanel();
    auto* panel = new QVBoxLayout(left);
    panel->setContentsMargins(23, 18, 23, 18);
    panel->setSpacing(8);
    auto* panelTitle = new QHBoxLayout;
    panelTitle->addWidget(makeLabel(tr("File inspection"), "h2"));
    panelTitle->addStretch();
    panelTitle->addWidget(makeTag(tr("Read only"), "good"));
    panel->addLayout(panelTitle);
    panel->addWidget(makeScroll(&rows_), 1);
    auto* how = makeButton(tr("How this game works") + QStringLiteral("  \u2192"), "link");
    how->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Maximum);
    connect(how, &QPushButton::clicked, this, &ProfilePage::howItWorksRequested);
    panel->addWidget(how);
    auto* links = new QHBoxLayout;
    auto* hardware = makeButton(tr("Review hardware") + QStringLiteral("  \u2192"), "link");
    connect(hardware, &QPushButton::clicked, this, &ProfilePage::hardwareRequested);
    links->addWidget(hardware);
    deep_ = makeButton(tr("Deeper analysis\xE2\x80\xA6"), "link", "layers");
    connect(deep_, &QPushButton::clicked, this, &ProfilePage::askDeepAnalysis);
    links->addWidget(deep_);
    links->addStretch();
    structure_ = makeButton(tr("Inspect structure"), "link", "arrow");
    structure_->setLayoutDirection(Qt::RightToLeft);
    connect(structure_, &QPushButton::clicked, this, &ProfilePage::structureRequested);
    links->addWidget(structure_);
    panel->addLayout(links);
    deepReason_ = makeLabel({}, "note", true);
    panel->addWidget(deepReason_);
    tools_ = makeButton(tr("Set up program analysis tools") + QStringLiteral("  \u2192"), "link");
    tools_->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Maximum);
    connect(tools_, &QPushButton::clicked, this, &ProfilePage::toolsRequested);
    panel->addWidget(tools_);
    columns->addWidget(left, 165);

    auto* right = new QVBoxLayout;
    right->setSpacing(17);
    graphicsCard_ = makePanel();
    auto* card = new QVBoxLayout(graphicsCard_);
    card->setContentsMargins(23, 21, 23, 21);
    card->setSpacing(10);
    card->addWidget(makeLabel(tr("EVIDENCE / GRAPHICS API"), "eyebrow"));
    graphicsTitle_ = makeLabel({}, "h2", true);
    card->addWidget(graphicsTitle_);
    card->addWidget(makeLabel(tr("The files reference a graphics library. Which render path runs needs confirmation during play."),
                              "secondary", true));
    graphicsModules_ = makeLabel({}, "code", true);
    card->addWidget(graphicsModules_);
    right->addWidget(graphicsCard_);
    auto* unknown = makePanel();
    auto* gaps = new QVBoxLayout(unknown);
    gaps->setContentsMargins(23, 21, 23, 21);
    gaps->setSpacing(10);
    gaps->addWidget(makeLabel(tr("What remains unknown"), "h3"));
    gaps->addWidget(makeLabel(tr("These files alone cannot establish FPS, memory pressure or which component limits a scene."),
                              "secondary", true));
    auto* test = makeButton(tr("Set up a test run") + QStringLiteral("  \u2192"), "link");
    test->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Maximum);
    connect(test, &QPushButton::clicked, this, &ProfilePage::captureRequested);
    gaps->addWidget(test);
    right->addWidget(unknown);
    right->addStretch();
    columns->addLayout(right, 100);
    page->addLayout(columns, 1);
    stack_->addWidget(content_);
}

ProfilePage::~ProfilePage() { operation_.request_stop(); }

void ProfilePage::setEmbedded(bool embedded) {
    outer_->setContentsMargins(embedded ? 0 : 32, embedded ? 0 : 27, embedded ? 0 : 32, embedded ? 0 : 24);
    title_->setVisible(!embedded);
    subtitle_->setVisible(!embedded);
}

void ProfilePage::setGame(const std::optional<GameId>& game) {
    if (busy_ && game != game_) operation_.request_stop();
    if (game != game_) {
        view_.reset();
        status_->clear();
    }
    game_ = game;
    reload();
}

void ProfilePage::reload() {
    const quint64 generation = ++generation_;
    if (!game_) {
        stack_->setCurrentWidget(noGame_);
        return;
    }
    stack_->setCurrentWidget(content_);
    AppController* controller = &controller_;
    controller_.run(
        [controller, id = *game_] {
            ProfileLoad load{application::loadGameProfile(controller->store(), id, application::systemNow()), {}};
            load.deep = application::deepAnalysisStatus(controller->store(), id);
            return load;
        },
        [this, generation](ProfileLoad load) {
            if (generation != generation_) return;
            if (!load.view) {
                status_->setText(text(load.view.error().userMessage));
                view_.reset();
            } else {
                view_ = load.view.value();
                show(*view_);
                emit loaded(*view_);
            }
            const bool available = load.deep.status == MetricStatus::Ok;
            deepReader_ = load.deep.reader;
            deep_->setProperty("available", available);
            deepReason_->setText(available ? QString() : tr("Deeper analysis is unavailable: %1").arg(text(load.deep.reason)));
            updateActions();
        });
}

void ProfilePage::updateActions() {
    const bool ready = view_.has_value();
    inspect_->setEnabled(ready);
    inspect_->setText(busy_ ? tr("Cancel") : view_ && view_->inspected ? tr("Inspect again") : tr("Inspect game files"));
    deep_->setEnabled(ready && !busy_ && deep_->property("available").toBool());
    structure_->setEnabled(ready && view_->inspected && !busy_);
    deepReason_->setVisible(!deepReason_->text().isEmpty());
    tools_->setVisible(!deepReason_->text().isEmpty());
    status_->setVisible(!status_->text().isEmpty());
}

void ProfilePage::show(const application::GameProfileView& view) {
    const QString program = view.game.executable.empty() ? tr("path not saved") : text(view.game.executable);
    QString subtitle = text(view.game.name) + " / " + program;
    if (view.inspected) subtitle += text(application::kDot) + tr("inspected %1").arg(text(view.inspectedWhen).toLower());
    subtitle_->setText(subtitle);

    QStringList notes;
    if (view.failed) notes << tr("The program could not be read as a Windows executable.");
    if (view.partial) notes << tr("Partial coverage: the folder scan stopped early.");
    for (const auto& note : view.notes) notes << text(note);
    status_->setText(notes.join(" "));

    clearLayout(rows_);
    if (!view.inspected) {
        rows_->addSpacing(24);
        rows_->addWidget(makeLabel(tr("This game has not been inspected yet. Inspection only reads files; the game is not started."),
                                   "secondary", true));
    }
    bool first = true;
    for (const auto& item : view.rows) {
        if (!first) rows_->addWidget(makeRule());
        first = false;
        auto* row = new QWidget;
        auto* line = new QHBoxLayout(row);
        line->setContentsMargins(0, 13, 0, 13);
        line->setSpacing(14);
        line->addWidget(makeIcon(text(item.icon), theme::kSecondary, 22), 0, Qt::AlignVCenter);
        auto* words = new QVBoxLayout;
        words->setSpacing(2);
        words->addWidget(makeLabel(text(item.title), "h3"));
        words->addWidget(makeLabel(text(item.detail), "note", true));
        line->addLayout(words, 1);
        const QString certainty = QString::fromLatin1(application::certaintyText(item.certainty));
        line->addWidget(makeTag(certainty, tone(item.certainty)), 0, Qt::AlignVCenter);
        row->setAccessibleName(text(item.title) + ": " + certainty + ". " + text(item.detail));
        rows_->addWidget(row);
    }
    rows_->addStretch();

    graphicsCard_->setVisible(!view.graphicsTitle.empty());
    graphicsTitle_->setText(text(view.graphicsTitle));
    QStringList modules;
    for (const auto& module : view.graphicsModules) modules << text(module);
    graphicsModules_->setText(modules.join("\n"));
}

void ProfilePage::askDeepAnalysis() {
    QMessageBox box(window());
    box.setWindowTitle(tr("Deeper analysis"));
    QString what;
    switch (deepReader_) {
        case application::DeepReader::GameCode:
            box.setText(tr("Analyze this game\xE2\x80\x99s code?"));
            what = tr("It reads the game\xE2\x80\x99s own code files while the game stays closed, and usually takes seconds.");
            break;
        case application::DeepReader::Ghidra:
            box.setText(tr("Analyze this program offline with Ghidra?"));
            what = tr("It reads a copy of the program while the game stays closed and can take several minutes.");
            break;
        case application::DeepReader::Unknown:
            box.setText(tr("Analyze this program offline?"));
            what = tr("It reads the files while the game stays closed. A Unity or .NET game usually takes seconds; other "
                      "programs are read with Ghidra and can take several minutes.");
            break;
    }
    box.setInformativeText(what + QStringLiteral("\n\n") +
                           tr("Some games\xE2\x80\x99 licence terms forbid this kind of analysis, and whether to run it is your "
                              "choice. Only continue if you are authorized to analyze this software. Protected programs are "
                              "refused."));
    auto* go = box.addButton(tr("I am authorized, analyze"), QMessageBox::AcceptRole);
    box.setDefaultButton(box.addButton(QMessageBox::Cancel));
    box.exec();
    if (box.clickedButton() == go) inspect(true);
}

void ProfilePage::inspect(bool deep) {
    if (!view_ || !game_) return;
    std::optional<std::filesystem::path> chosen;
    if (view_->game.executable.empty()) {
        const QString file = QFileDialog::getOpenFileName(window(), tr("Choose the game\xE2\x80\x99s program"), {},
                                                          tr("Programs (*.exe)"));
        if (file.isEmpty()) return;
        chosen = std::filesystem::path(file.toStdWString());
    }
    operation_ = std::stop_source();
    busy_ = true;
    status_->setText(deep && deepReader_ == application::DeepReader::GameCode
                         ? tr("Reading the game\xE2\x80\x99s code. Cancel stops it.")
                     : deep ? tr("Analyzing. This can take several minutes; Cancel stops it.")
                          : tr("Reading the game\xE2\x80\x99s files\xE2\x80\xA6"));
    updateActions();
    AppController* controller = &controller_;
    controller_.run(
        [controller, id = *game_, deep, chosen, stop = operation_.get_token()] {
            std::unique_ptr<inspection::IDeepAnalyzer> analyzer;
            if (deep) analyzer = application::makeDeepAnalyzer(controller->store());
            inspection::InspectionService service(controller->store(), analyzer.get());
            inspection::InspectOptions options;
            options.deep = deep;
            options.confirmAuthorized = deep;
            options.pathOverride = chosen;
            const auto result = service.inspect(id, options, stop);
            return result ? std::optional<Error>() : std::optional<Error>(result.error());
        },
        [this](std::optional<Error> error) {
            busy_ = false;
            emit libraryChanged();
            if (error) {
                status_->setText(operation_.stop_requested() ? tr("Inspection canceled.") : text(error->userMessage));
                updateActions();
                return;
            }
            reload();
        });
}

StructurePage::StructurePage(QWidget* parent) : QWidget(parent) {
    setObjectName("page");
    auto* page = new QVBoxLayout(this);
    page->setContentsMargins(32, 27, 32, 24);
    page->setSpacing(20);
    page_ = page;
    auto* heading = makeHeading(tr("Structure and evidence"), &title_, &subtitle_);
    auto* back = makeButton(tr("Back to profile"), {}, "back");
    connect(back, &QPushButton::clicked, this, &StructurePage::backRequested);
    heading->addWidget(back, 0, Qt::AlignVCenter);
    page->addLayout(heading);
    codeCoverage_ = makeLabel({}, "note", true);
    page->addWidget(codeCoverage_);

    auto* columns = new QHBoxLayout;
    columns->setSpacing(23);
    auto* left = makePanel();
    auto* panel = new QVBoxLayout(left);
    panel->setContentsMargins(23, 18, 23, 18);
    panel->setSpacing(8);
    auto* title = new QHBoxLayout;
    title->addWidget(makeLabel(tr("Subsystems"), "h2"));
    title->addStretch();
    coverage_ = makeTag({}, "warn");
    title->addWidget(coverage_);
    panel->addLayout(title);
    panel->addWidget(makeScroll(&list_), 1);
    group_ = new QButtonGroup(this);
    connect(group_, &QButtonGroup::idClicked, this, &StructurePage::showArea);
    columns->addWidget(left, 130);

    auto* right = makePanel();
    auto* frame = new QVBoxLayout(right);
    frame->setContentsMargins(29, 24, 25, 20);
    QVBoxLayout* detail = nullptr;
    frame->addWidget(makeScroll(&detail));   // in a small window the words scroll instead of being cut off
    detail->setSpacing(10);
    eyebrow_ = makeLabel({}, "eyebrow");
    heading_ = makeLabel({}, "h2");
    explain_ = makeLabel({}, "secondary", true);
    references_ = new QPlainTextEdit;
    references_->setObjectName("code");
    references_->setReadOnly(true);
    references_->setLineWrapMode(QPlainTextEdit::NoWrap);
    references_->setAccessibleName(tr("References found in the files"));
    references_->setMinimumHeight(150);
    conclusion_ = makeLabel({}, "secondary", true);
    detail->addWidget(eyebrow_);
    detail->addWidget(heading_);
    detail->addWidget(explain_);
    detail->addWidget(references_, 1);
    detail->addWidget(makeRule());
    detail->addWidget(makeLabel(tr("What can we conclude?"), "h3"));
    detail->addWidget(conclusion_);
    detail->addWidget(makeRule());
    detail->addWidget(makeTag(tr("Runtime evidence needed"), "warn"), 0, Qt::AlignLeft);
    columns->addWidget(right, 100);
    page->addLayout(columns, 1);
}

void StructurePage::setEmbedded(bool embedded) {
    page_->setContentsMargins(embedded ? 0 : 32, embedded ? 0 : 27, embedded ? 0 : 32, embedded ? 0 : 24);
    title_->setVisible(!embedded);
    subtitle_->setVisible(!embedded);
}

void StructurePage::show(const application::GameProfileView& view) {
    view_ = view;
    subtitle_->setText(text(view.game.name) + " / " + tr("Read-only inspection of the files"));
    coverage_->setText(view.partial ? tr("Partial coverage") : tr("Static evidence only"));
    codeCoverage_->setText(text(view.codeCoverage));
    codeCoverage_->setVisible(!view.codeCoverage.empty());
    for (auto* button : group_->buttons()) group_->removeButton(button);
    clearLayout(list_);
    int index = 0;
    for (const auto& area : view.subsystems) {
        auto* row = new QPushButton;
        row->setProperty("variant", "choice");
        row->setCheckable(true);
        row->setCursor(Qt::PointingHandCursor);
        const QString certainty = QString::fromLatin1(application::certaintyText(area.certainty));
        row->setAccessibleName(text(area.title) + ": " + certainty + ". " + text(area.summary));
        auto* line = new QHBoxLayout(row);
        line->setContentsMargins(13, 8, 13, 8);
        line->setSpacing(14);
        line->addWidget(makeIcon(text(area.icon), theme::kSecondary, 22), 0, Qt::AlignVCenter);
        auto* words = new QVBoxLayout;
        words->setSpacing(2);
        words->addStretch();
        words->addWidget(makeLabel(text(area.title), "h3"));
        words->addWidget(new ElidedLabel(text(area.summary), "note"));
        words->addStretch();
        line->addLayout(words, 1);
        line->addWidget(makeTag(certainty, tone(area.certainty)), 0, Qt::AlignVCenter);
        for (auto* child : row->findChildren<QWidget*>()) child->setAttribute(Qt::WA_TransparentForMouseEvents);
        group_->addButton(row, index++);
        list_->addWidget(row);
    }
    list_->addStretch();
    select(0);
}

void StructurePage::select(int area) {
    if (auto* button = group_->button(area)) {
        button->setChecked(true);
        showArea(area);
    }
}

void StructurePage::showArea(int index) {
    if (!view_ || index < 0 || index >= static_cast<int>(view_->subsystems.size())) return;
    const auto& area = view_->subsystems[static_cast<std::size_t>(index)];
    eyebrow_->setText(text(area.title).toUpper());

    bool imports = false, code = false;
    QString listing;
    for (const auto& group : area.references) {
        imports = imports || text(group.module).endsWith(".dll", Qt::CaseInsensitive);
        code = code || text(group.module).startsWith("Program code") || text(group.module) == "Game code";
        listing += text(group.module) + "\n";
        for (std::size_t i = 0; i < group.items.size(); ++i) {
            const bool last = i + 1 == group.items.size();
            // A chain of calls reads down the page, one step per line, instead of running off its right edge.
            QString item = text(group.items[i]);
            if (group.module == "Game code")
                item.replace(QStringLiteral(" > "),
                             (last ? QStringLiteral("\n     \u2192 ") : QStringLiteral("\n\u2502    \u2192 ")));
            listing += (last ? QStringLiteral("\u2514\u2500 ") : QStringLiteral("\u251C\u2500 ")) + item + "\n";
        }
    }
    if (area.references.empty())
        heading_->setText(tr("No references found"));
    else
        heading_->setText(imports && !code ? tr("Imported functions and libraries") : tr("Found in the files"));
    explain_->setText(text(area.explanation));
    references_->setVisible(!area.references.empty());
    references_->setPlainText(listing.trimmed());
    QStringList conclusions;
    for (const auto& conclusion : area.conclusions) conclusions << text(conclusion);
    conclusions << text(area.cannotShow);
    conclusion_->setText(conclusions.join(" "));
}

}  // namespace ludoris::desktop
