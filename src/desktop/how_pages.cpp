#include "how_pages.h"

#include "application/format.h"
#include "application/game_analysis.h"
#include "widgets.h"

#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QScrollArea>
#include <QVBoxLayout>

namespace ludoris::desktop {

namespace {

QString text(const std::string& value) { return QString::fromStdString(value); }

QString tone(analysis::traits::Level level) {
    if (level == analysis::traits::Level::Observed || level == analysis::traits::Level::Likely) return QStringLiteral("good");
    return level == analysis::traits::Level::Possible ? QStringLiteral("warn") : QString();
}

QWidget* makeScroll(QVBoxLayout** content) {
    auto* scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto* holder = new QWidget;
    holder->setObjectName("bare");
    *content = new QVBoxLayout(holder);
    (*content)->setContentsMargins(0, 0, 8, 0);
    (*content)->setSpacing(8);
    scroll->setWidget(holder);
    scroll->viewport()->setAutoFillBackground(false);
    holder->setAutoFillBackground(false);
    return scroll;
}

// One item: its title and how sure it is, the sentence, and "Why?" which lists what it rests on.
QWidget* itemRow(const application::TraitItem& item, QWidget** find) {
    auto* row = new QWidget;
    auto* column = new QVBoxLayout(row);
    column->setContentsMargins(0, 8, 0, 8);
    column->setSpacing(4);
    auto* head = new QHBoxLayout;
    head->addWidget(makeLabel(text(item.title), "h3"));
    head->addStretch();
    head->addWidget(makeTag(text(item.confidence), tone(item.level)), 0, Qt::AlignVCenter);
    column->addLayout(head);
    column->addWidget(makeLabel(text(item.text), "secondary", true));

    auto* actions = new QHBoxLayout;
    actions->setSpacing(16);
    if (!item.evidence.empty() || !item.against.empty()) {
        QStringList lines;
        for (const auto& line : item.evidence) lines << text(line);
        for (const auto& line : item.against) lines << QStringLiteral("Against: ") + text(line);
        auto* evidence = makeLabel(lines.join("\n"), "note", true);
        evidence->setTextInteractionFlags(Qt::TextSelectableByMouse);
        evidence->hide();
        auto* why = makeButton(HowItWorksPage::tr("Why?"), "link");
        why->setCheckable(true);
        why->setAccessibleName(HowItWorksPage::tr("Why: %1").arg(text(item.title)));
        QObject::connect(why, &QPushButton::toggled, evidence, &QWidget::setVisible);
        actions->addWidget(why);
        actions->addStretch();
        column->addLayout(actions);
        column->addWidget(evidence);
    } else {
        actions->addStretch();
        column->addLayout(actions);
    }
    if (find && !item.experiment.empty()) {
        auto* button = makeButton(HowItWorksPage::tr("Find out") + QStringLiteral("  \u2192"), "link");
        button->setAccessibleName(HowItWorksPage::tr("Find out: %1").arg(text(item.experimentLabel)));
        button->setToolTip(text(item.experimentLabel));
        actions->insertWidget(actions->count() - 1, button);
        *find = button;
    }
    return row;
}

void addItems(QVBoxLayout* into, const std::vector<application::TraitItem>& items,
              const std::function<void(const std::string&)>& findOut) {
    std::optional<analysis::traits::Group> group;
    for (const auto& item : items) {
        if (group != item.group) {
            group = item.group;
            into->addSpacing(8);
            into->addWidget(makeLabel(text(application::groupTitle(item.group)).toUpper(), "eyebrow"));
        } else {
            into->addWidget(makeRule());
        }
        QWidget* find = nullptr;
        into->addWidget(itemRow(item, findOut ? &find : nullptr));
        if (auto* button = qobject_cast<QPushButton*>(find))
            QObject::connect(button, &QPushButton::clicked, button, [findOut, id = item.experiment] { findOut(id); });
    }
    into->addStretch();
}

// What the engine's own files and log say, with where each line was read.
void addEngine(QVBoxLayout* into, const application::EngineSection& section) {
    into->addWidget(makeLabel(section.engine == "unity" ? QStringLiteral("UNITY ENGINE")
                              : section.engine == "unreal" ? QStringLiteral("UNREAL ENGINE") : QStringLiteral("ENGINE"),
                              "eyebrow"));
    for (const auto& line : section.lines) {
        auto* row = new QWidget;
        auto* column = new QVBoxLayout(row);
        column->setContentsMargins(0, 6, 0, 6);
        column->setSpacing(2);
        column->addWidget(makeLabel(text(line.text), "secondary", true));
        column->addWidget(makeLabel(text(line.how) + (line.observed ? QString() : HowItWorksPage::tr(" Likely, not certain.")),
                                    "note", true));
        row->setAccessibleName(text(line.text));
        into->addWidget(row);
    }
}

}  // namespace

void showTraits(QWidget* parent, const std::vector<application::TraitItem>& items) {
    QDialog dialog(parent);
    dialog.setWindowTitle(HowItWorksPage::tr("What this recording showed"));
    dialog.resize(620, 560);
    auto* column = new QVBoxLayout(&dialog);
    QVBoxLayout* list = nullptr;
    column->addWidget(makeScroll(&list), 1);
    addItems(list, items, {});
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    column->addWidget(buttons);
    dialog.exec();
}

HowItWorksPage::HowItWorksPage(AppController& controller, QWidget* parent) : QWidget(parent), controller_(controller) {
    setObjectName("page");
    auto* page = new QVBoxLayout(this);
    page->setContentsMargins(32, 27, 32, 24);
    page->setSpacing(20);
    auto* heading = new QHBoxLayout;
    heading->setSpacing(12);
    auto* titles = new QVBoxLayout;
    titles->setSpacing(2);
    title_ = makeLabel(tr("How this game works"), "h1");
    titles->addWidget(title_);
    subtitle_ = makeLabel({}, "secondary", true);
    titles->addWidget(subtitle_);
    heading->addLayout(titles, 1);
    back_ = makeButton(tr("Back to profile"), {}, "back");
    connect(back_, &QPushButton::clicked, this, &HowItWorksPage::backRequested);
    heading->addWidget(back_, 0, Qt::AlignVCenter);
    page->addLayout(heading);
    page_ = page;
    status_ = makeLabel({}, "secondary", true);
    page->addWidget(status_);

    auto* columns = new QHBoxLayout;
    columns->setSpacing(18);
    auto* left = makePanel();
    auto* panel = new QVBoxLayout(left);
    panel->setContentsMargins(23, 18, 23, 18);
    panel->addWidget(makeScroll(&items_), 1);
    columns->addWidget(left, 165);

    auto* right = makePanel();
    auto* side = new QVBoxLayout(right);
    side->setContentsMargins(23, 21, 23, 21);
    side->setSpacing(8);
    side->addWidget(makeLabel(tr("Find out"), "h2"));
    side->addWidget(makeLabel(tr("Record, change one thing yourself, record again. Ludoris never changes a setting."),
                              "secondary", true));
    question_ = new QComboBox;
    question_->setAccessibleName(tr("Question"));
    for (const auto& t : application::experimentTemplates()) question_->addItem(text(t.question), text(t.id));
    side->addWidget(question_);
    instructions_ = makeLabel({}, "note", true);
    side->addWidget(instructions_);
    first_ = new QComboBox;
    first_->setAccessibleName(tr("Recording made before the change"));
    side->addWidget(first_);
    auto* actions = new QHBoxLayout;
    start_ = makeButton(tr("Start with this recording"), "primary");
    connect(start_, &QPushButton::clicked, this, &HowItWorksPage::start);
    actions->addWidget(start_);
    auto* record = makeButton(tr("Record") + QStringLiteral("  \u2192"), "link");
    connect(record, &QPushButton::clicked, this, &HowItWorksPage::captureRequested);
    actions->addWidget(record);
    actions->addStretch();
    side->addLayout(actions);
    side->addWidget(makeRule());
    side->addWidget(makeScroll(&experiments_), 1);
    columns->addWidget(right, 100);
    page->addLayout(columns, 1);

    const auto describe = [this] {
        const auto* t = application::experimentTemplate(question_->currentData().toString().toStdString());
        if (!t) return;
        instructions_->setText(tr("Change: %1\nKeep the same: %2").arg(text(t->change), text(t->keepSame)));
    };
    connect(question_, &QComboBox::currentIndexChanged, this, describe);
    describe();
}

void HowItWorksPage::setEmbedded(bool embedded) {
    page_->setContentsMargins(embedded ? 0 : 32, embedded ? 0 : 27, embedded ? 0 : 32, embedded ? 0 : 24);
    title_->setVisible(!embedded);
    back_->setVisible(!embedded);
}

void HowItWorksPage::setGame(const std::optional<GameId>& game) {
    // Kept as it is while nothing it shows has changed: reading it again takes several seconds.
    if (game && game == game_) {
        if (loading_) return;
        if (!stamp_.empty()) {
            const auto now = application::gameStamp(controller_.store(), *game, application::systemNow());
            if (now && now.value() == stamp_) return;
        }
    }
    if (game != game_) {
        status_->clear();
        clearLayout(items_);
        clearLayout(experiments_);
        sessions_.clear();
        first_->clear();
    }
    game_ = game;
    reload();
}

void HowItWorksPage::reload() {
    const quint64 generation = ++generation_;
    if (!game_) {
        subtitle_->setText(tr("Choose a game in your library first."));
        start_->setEnabled(false);
        return;
    }
    status_->setText(tr("Reading\xE2\x80\xA6"));
    status_->show();
    loading_ = true;
    stamp_.clear();
    AppController* controller = &controller_;
    controller_.load(
        Lane::Screens,
        [controller, id = *game_](storage::Store& reader) {
            application::analyzePending(controller->store(), reader, id);
            const auto stamp = application::gameStamp(reader, id, application::systemNow());
            return Loaded{application::howItWorks(reader, id), application::experimentsFor(reader, id),
                          application::experimentSessions(reader, id), application::engineSection(reader, id),
                          stamp ? stamp.value() : std::string()};
        },
        [this, generation](Loaded loaded) {
            if (generation != generation_) return;
            loading_ = false;
            if (loaded.view) stamp_ = loaded.stamp;
            show(loaded);
        });
}

void HowItWorksPage::show(const Loaded& loaded) {
    clearLayout(items_);
    if (!loaded.view) {
        status_->setText(text(loaded.view.error().userMessage));
        return;
    }
    status_->hide();
    const auto& view = loaded.view.value();
    QString subtitle = text(view.gameName) + QStringLiteral(" / ") + tr("%n recording(s)", nullptr, view.recordings);
    if (view.otherBuildRecordings > 0)
        subtitle += tr("; %n of another version of the program left out", nullptr, view.otherBuildRecordings);
    subtitle_->setText(subtitle);
    if (loaded.engine && !loaded.engine.value().lines.empty()) addEngine(items_, loaded.engine.value());
    addItems(items_, view.items, [this](const std::string& experiment) {
        const int index = question_->findData(text(experiment));
        if (index >= 0) question_->setCurrentIndex(index);
        question_->setFocus();
    });
    showExperiments(loaded);
}

void HowItWorksPage::showExperiments(const Loaded& loaded) {
    sessions_ = loaded.sessions ? loaded.sessions.value() : std::vector<application::SessionChoice>{};
    first_->clear();
    for (const auto& s : sessions_) first_->addItem(text(s.title));
    first_->setVisible(!sessions_.empty());
    start_->setEnabled(!sessions_.empty());

    clearLayout(experiments_);
    if (!loaded.experiments) {
        experiments_->addWidget(makeLabel(text(loaded.experiments.error().userMessage), "secondary", true));
        experiments_->addStretch();
        return;
    }
    if (sessions_.empty()) experiments_->addWidget(makeLabel(tr("Record the game once to start."), "secondary", true));
    for (const auto& e : loaded.experiments.value()) {
        auto* row = new QWidget;
        auto* column = new QVBoxLayout(row);
        column->setContentsMargins(0, 6, 0, 6);
        column->setSpacing(4);
        column->addWidget(makeLabel(text(e.question), "h3", true));
        column->addWidget(makeLabel(tr("First: %1").arg(text(e.baselineTitle)), "note", true));
        const auto* t = application::experimentTemplate(e.templateId);
        const bool oneRecording = t && t->oneRecording;
        auto* buttons = new QHBoxLayout;
        if (e.done) {
            if (!oneRecording) column->addWidget(makeLabel(tr("Second: %1").arg(text(e.candidateTitle)), "note", true));
            column->addWidget(makeLabel(text(e.summary), "secondary", true));
            for (const auto& note : e.notes) column->addWidget(makeLabel(text(note), "note", true));
        } else if (oneRecording) {
            column->addWidget(makeLabel(text(e.change), "secondary", true));
            auto* judge = makeButton(tr("Look at that recording"), {});
            connect(judge, &QPushButton::clicked, this, [this, id = e.id] { finish(id, std::nullopt); });
            buttons->addWidget(judge);
        } else {
            column->addWidget(makeLabel(tr("Now: %1 Then record again and choose it here.").arg(text(e.change)), "secondary", true));
            auto* second = new QComboBox;
            second->setAccessibleName(tr("Recording made after the change"));
            for (const auto& s : sessions_) second->addItem(text(s.title));
            column->addWidget(second);
            auto* compare = makeButton(tr("Compare"), "primary");
            connect(compare, &QPushButton::clicked, this, [this, second, id = e.id] {
                const int index = second->currentIndex();
                if (index >= 0 && index < static_cast<int>(sessions_.size()))
                    finish(id, sessions_[static_cast<std::size_t>(index)].id);
            });
            buttons->addWidget(compare);
        }
        auto* forget = makeButton(tr("Remove"), "link");
        connect(forget, &QPushButton::clicked, this, [this, id = e.id] { remove(id); });
        buttons->addWidget(forget);
        buttons->addStretch();
        column->addLayout(buttons);
        experiments_->addWidget(row);
        experiments_->addWidget(makeRule());
    }
    experiments_->addStretch();
}

void HowItWorksPage::start() {
    const int index = first_->currentIndex();
    if (!game_ || index < 0 || index >= static_cast<int>(sessions_.size())) return;
    AppController* controller = &controller_;
    controller_.run(
        [controller, id = *game_, kind = question_->currentData().toString().toStdString(),
         session = sessions_[static_cast<std::size_t>(index)].id] {
            const auto started = application::startExperiment(controller->store(), id, kind, session);
            return started ? std::string() : started.error().userMessage;
        },
        [this](std::string error) {
            if (error.empty()) reload();
            else {
                status_->setText(text(error));
                status_->show();
            }
        });
}

void HowItWorksPage::finish(const std::string& experiment, const std::optional<SessionId>& second) {
    status_->setText(tr("Comparing\xE2\x80\xA6"));
    status_->show();
    AppController* controller = &controller_;
    controller_.run(
        [controller, experiment, candidate = second.value_or(SessionId{})] {
            const auto done = application::finishExperiment(controller->store(), experiment, candidate);
            return done ? std::string() : done.error().userMessage;
        },
        [this](std::string error) {
            if (error.empty()) reload();
            else status_->setText(text(error));
        });
}

void HowItWorksPage::remove(const std::string& experiment) {
    AppController* controller = &controller_;
    controller_.run(
        [controller, experiment] {
            const auto removed = application::removeExperiment(controller->store(), experiment);
            return removed ? std::string() : removed.error().userMessage;
        },
        [this](std::string error) {
            if (error.empty()) reload();
            else {
                status_->setText(text(error));
                status_->show();
            }
        });
}

}  // namespace ludoris::desktop
