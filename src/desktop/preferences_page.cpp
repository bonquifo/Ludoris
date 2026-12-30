#include "preferences_page.h"

#include "application/format.h"
#include "platform/app_paths.h"
#include "platform/autostart.h"
#include "storage/maintenance.h"
#include "widgets.h"

#include <QComboBox>
#include <QSpinBox>
#include <QCoreApplication>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QMessageBox>
#include <QPointer>
#include <QSignalBlocker>
#include <QVBoxLayout>

#include <filesystem>

namespace ludoris::desktop {

namespace {

std::filesystem::path program() { return std::filesystem::path(QCoreApplication::applicationFilePath().toStdWString()).make_preferred(); }

QVBoxLayout* panelLayout(QFrame* panel) {
    auto* layout = new QVBoxLayout(panel);
    layout->setContentsMargins(29, 24, 29, 24);
    layout->setSpacing(10);
    return layout;
}

ToggleSwitch* row(QVBoxLayout* list, const QString& title, const QString& text, bool on, QWidget* below = nullptr) {
    auto* line = new QHBoxLayout;
    line->setContentsMargins(0, 6, 0, 6);
    auto* words = new QVBoxLayout;
    words->setSpacing(3);
    words->addWidget(makeLabel(title, "h3"));
    words->addWidget(makeLabel(text, "note", true));
    if (below) words->addWidget(below, 0, Qt::AlignLeft);   // a choice that belongs to this switch
    line->addLayout(words, 1);
    auto* toggle = new ToggleSwitch(title);
    toggle->setChecked(on);
    toggle->setAccessibleDescription(text);
    line->addWidget(toggle, 0, Qt::AlignVCenter);
    list->addLayout(line);
    list->addWidget(makeRule());
    return toggle;
}

}  // namespace

PreferencesPage::PreferencesPage(AppController& controller, CaptureController& capture, QWidget* parent)
    : Page(tr("Preferences"), parent), controller_(controller), capture_(capture) {}

void PreferencesPage::open() {
    begin({});
    setSubtitle(tr("Local capture and storage / Recommended defaults"));
    Destination library;
    addAction(tr("Return to library") + QStringLiteral("  \u2192"), "link", {}, library);

    const auto stored = [this](const char* key) { return controller_.flag(key); };
    const auto bind = [this](ToggleSwitch* toggle, const char* key) {
        connect(toggle, &ToggleSwitch::toggled, this, [this, key](bool on) { controller_.setFlag(key, on); });
    };

    auto* columns = new QHBoxLayout;
    columns->setSpacing(23);
    auto* behaviour = makePanel();
    auto* left = panelLayout(behaviour);
    left->addWidget(makeLabel(tr("Background behavior"), "h2"));
    auto* startup = row(left, tr("Start with Windows"), tr("Open Ludoris when you sign in, in the tray while watching."),
                        startsWithWindows(program()));
    connect(startup, &ToggleSwitch::toggled, this, [this, startup](bool on) {
        if (const auto status = setStartWithWindows(on, program()); !status) {
            setStatus(qs(status.error().userMessage));
            const QSignalBlocker block(startup);
            startup->setChecked(!on);
            return;
        }
        controller_.setFlag("background.start_with_windows", on);
    });
    auto* watch = row(left, tr("Watch for game launches"),
                      tr("Record library games as they start. Ludoris stays in the tray and checks running programs every 2 seconds."),
                      stored("background.watch_for_games"));
    connect(watch, &ToggleSwitch::toggled, this, [this](bool on) {
        controller_.setFlag("background.watch_for_games", on);
        emit watchChanged(on);
    });
    bind(row(left, tr("Offer to add new games"),
             tr("While watching, ask about a full-screen program that is not in your library."),
             stored("background.offer_new_games")),
         "background.offer_new_games");
    auto* corner = new QComboBox;
    corner->setAccessibleName(tr("Readout corner"));
    corner->addItem(tr("Top left corner"), "top_left");
    corner->addItem(tr("Top right corner"), "top_right");
    corner->addItem(tr("Bottom left corner"), "bottom_left");
    corner->addItem(tr("Bottom right corner"), "bottom_right");
    corner->setCurrentIndex(std::max(0, corner->findData(qs(controller_.preference("overlay.corner", "top_left")))));
    connect(corner, &QComboBox::currentIndexChanged, this, [this, corner] {
        controller_.setPreference("overlay.corner", corner->currentData().toString().toStdString());
    });
    auto* rateShown = new QComboBox;
    rateShown->setAccessibleName(tr("Readout frame rate"));
    rateShown->addItem(tr("Frames drawn"), "drawn");
    rateShown->addItem(tr("Frames shown on screen"), "shown");
    rateShown->addItem(tr("Both"), "both");
    rateShown->setCurrentIndex(std::max(0, rateShown->findData(qs(controller_.preference("overlay.rate", "drawn")))));
    connect(rateShown, &QComboBox::currentIndexChanged, this, [this, rateShown] {
        controller_.setPreference("overlay.rate", rateShown->currentData().toString().toStdString());
    });
    auto* readout = new QWidget;
    readout->setObjectName("bare");
    auto* readoutChoices = new QHBoxLayout(readout);
    readoutChoices->setContentsMargins(0, 0, 0, 0);
    readoutChoices->addWidget(corner);
    readoutChoices->addWidget(rateShown);
    bind(row(left, tr("In-game readout"),
             tr("Frame rate and recording time in a corner of the game while recording. Not over exclusive fullscreen."),
             stored("overlay.enabled"), readout),
         "overlay.enabled");
    bind(row(left, tr("Minimize during capture"), tr("Keep controls in the system tray."), stored("background.minimize_during_capture")),
         "background.minimize_during_capture");
    bind(row(left, tr("Pause file analysis during play"), tr("Defer heavy work until the game closes."),
             stored("background.pause_analysis_during_play")),
         "background.pause_analysis_during_play");
    bind(row(left, tr("Run in background after closing"), tr("Keep Ludoris active when the window closes."),
             stored("background.run_after_close")),
         "background.run_after_close");
    left->addStretch();
    columns->addWidget(behaviour, 1);

    auto* storage = makePanel();
    auto* right = panelLayout(storage);
    auto* top = new QHBoxLayout;
    top->addWidget(makeLabel(tr("Data and diagnostics"), "h2"));
    top->addStretch();
    top->addWidget(makeTag(tr("Local only"), "good"));
    right->addLayout(top);
    bind(row(right, tr("Save session summaries"),
             tr("Keep results on this PC. When off, new recordings are deleted when Ludoris closes."),
             stored("privacy.save_summaries")),
         "privacy.save_summaries");
    bind(row(right, tr("Record thread names and load"),
             tr("How busy each of a game's threads is, using the lowest query right. Skipped for games with anti-cheat."),
             stored("capture.sample_threads")),
         "capture.sample_threads");
    auto* limit = new QSpinBox;
    limit->setRange(0, 120);
    limit->setSuffix(tr(" min"));
    limit->setSpecialValueText(tr("No limit"));
    limit->setAccessibleName(tr("Longest recording"));
    limit->setValue(std::clamp(controller_.number("capture.record_limit_s", 0) / 60, 0, 120));
    connect(limit, &QSpinBox::valueChanged, this,
            [this](int minutes) { controller_.setNumber("capture.record_limit_s", minutes * 60); });
    auto* limitLine = new QHBoxLayout;
    limitLine->setContentsMargins(0, 6, 0, 6);
    auto* limitWords = new QVBoxLayout;
    limitWords->setSpacing(3);
    limitWords->addWidget(makeLabel(tr("Longest recording"), "h3"));
    limitWords->addWidget(makeLabel(tr("No limit records from launch until the game closes. A limit can be 1 minute to 2 hours."), "note", true));
    limitLine->addLayout(limitWords, 1);
    limitLine->addWidget(limit, 0, Qt::AlignVCenter);
    right->addLayout(limitLine);
    right->addWidget(makeRule());
    bind(row(right, tr("Keep raw traces"), tr("Raw data may include paths and process names."), stored("capture.retain_raw")),
         "capture.retain_raw");
    bind(row(right, tr("Include file paths in exports"), tr("Off by default for shared reports."),
             stored("privacy.include_paths_in_exports")),
         "privacy.include_paths_in_exports");

    right->addWidget(makeLabel(tr("Capture safeguards"), "h3"));
    right->addWidget(makeLabel(tr("No injected code, automatic tuning or network uploads. Collection stops when a "
                                  "recording limit is reached."), "secondary", true));
    Destination limited;
    limited.screen = Screen::Limited;
    right->addWidget(link(tr("View limited mode"), limited));
    right->addWidget(makeRule());
    auto* store = new QHBoxLayout;
    usage_ = makeLabel({}, "note", true);
    store->addWidget(usage_, 1);
    auto* remove = makeButton(tr("Delete all recordings\xE2\x80\xA6"));
    connect(remove, &QPushButton::clicked, this, &PreferencesPage::deleteRecordings);
    store->addWidget(remove);
    right->addLayout(store);
    right->addStretch();
    columns->addWidget(storage, 1);
    body()->addLayout(columns);
    body()->addWidget(makeToolsPanel());
    body()->addStretch();
    showUsage();
    showTools();
    emit loaded();
}

QWidget* PreferencesPage::makeToolsPanel() {
    auto* panel = makePanel();
    auto* layout = panelLayout(panel);
    layout->addWidget(makeLabel(tr("Program analysis tools"), "h2"));
    layout->addWidget(makeLabel(tr("Deeper analysis of games without readable code files uses Ghidra and Java. Both come with "
                                   "Ludoris, so there is nothing to set up. You can choose your own copies instead."),
                                "note", true));
    const auto add = [this, layout](const QString& title, const QString& name, application::AnalysisTool tool) {
        ToolRow made;
        auto* line = new QHBoxLayout;
        line->setSpacing(12);
        auto* words = new QVBoxLayout;
        words->setSpacing(3);
        words->addWidget(makeLabel(title, "h3"));
        made.detail = makeLabel({}, "note", true);
        words->addWidget(made.detail);
        line->addLayout(words, 1);
        auto* choose = makeButton(tr("Choose folder\xE2\x80\xA6"));
        choose->setAccessibleName(tr("Choose the %1 folder").arg(name));
        connect(choose, &QPushButton::clicked, this, [this, tool] { chooseTool(tool); });
        line->addWidget(choose, 0, Qt::AlignVCenter);
        made.clear = makeButton(tr("Clear"));
        made.clear->setAccessibleName(tr("Clear the %1 folder").arg(name));
        made.clear->setEnabled(false);
        connect(made.clear, &QPushButton::clicked, this, [this, tool] {
            AppController* c = &controller_;
            controller_.run(
                [c, tool] {
                    const auto status = application::clearAnalysisTool(c->store(), tool);
                    return status ? std::string() : status.error().userMessage;
                },
                [this](std::string error) {
                    setStatus(qs(error));
                    showTools();
                });
        });
        line->addWidget(made.clear, 0, Qt::AlignVCenter);
        layout->addLayout(line);
        return made;
    };
    ghidra_ = add(tr("Ghidra"), tr("Ghidra"), application::AnalysisTool::Ghidra);
    java_ = add(tr("Java (JDK)"), tr("Java"), application::AnalysisTool::Java);
    return panel;
}

void PreferencesPage::showTools() {
    AppController* c = &controller_;
    QPointer<QLabel> ghidra = ghidra_.detail;
    controller_.run(
        [c] { return application::loadAnalysisTools(c->store(), executableDirectory()); },
        [this, ghidra](application::AnalysisTools tools) {
            if (!ghidra || ghidra != ghidra_.detail) return;   // the page was rebuilt meanwhile
            const auto fill = [](const ToolRow& row, const application::ToolState& state) {
                QString text = qs(state.detail);
                if (!state.folder.empty()) text += QStringLiteral("\n") + qs(state.folder);
                row.detail->setText(text);
                row.clear->setEnabled(state.saved);
            };
            fill(ghidra_, tools.ghidra);
            fill(java_, tools.java);
        });
}

void PreferencesPage::chooseTool(application::AnalysisTool tool) {
    const QString folder = QFileDialog::getExistingDirectory(
        window(), tool == application::AnalysisTool::Ghidra ? tr("Choose the Ghidra folder") : tr("Choose the Java (JDK) folder"));
    if (folder.isEmpty()) return;
    AppController* c = &controller_;
    controller_.run(
        [c, tool, chosen = std::filesystem::path(folder.toStdWString())] {
            const auto status = application::chooseAnalysisTool(c->store(), tool, chosen, executableDirectory());
            return status ? std::string() : status.error().userMessage;
        },
        [this](std::string error) {
            setStatus(qs(error));
            showTools();
        });
}

void PreferencesPage::showUsage() {
    AppController* c = &controller_;
    QPointer<QLabel> label = usage_;
    controller_.run(
        [c] {
            storage::MaintenanceService maintenance(c->store());
            return maintenance.usage();
        },
        [this, label](Result<storage::UsageReport> usage) {
            if (!label) return;
            label->setText(usage ? tr("%1 recordings \xC2\xB7 %2 stored on this PC")
                                       .arg(usage.value().sessions)
                                       .arg(qs(application::bytes(usage.value().totalBytes)))
                                 : qs(usage.error().userMessage));
        });
}

void PreferencesPage::deleteRecordings() {
    if (capture_.active()) {
        setStatus(tr("Finish or discard the current capture first."));
        return;
    }
    if (QMessageBox::question(this, tr("Delete all recordings"),
                              tr("Delete every recording and its analysis from this PC? Your game list stays. This cannot be "
                                 "undone."),
                              QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Yes)
        return;
    AppController* c = &controller_;
    controller_.run(
        [c] {
            storage::MaintenanceService maintenance(c->store());
            const auto report = maintenance.purge(PurgeScope::Sessions, true);
            return report ? std::string() : report.error().userMessage;
        },
        [this](std::string error) {
            if (error.empty()) showUsage();
            else setStatus(qs(error));
        });
}

}  // namespace ludoris::desktop
