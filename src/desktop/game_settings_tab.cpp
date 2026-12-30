#include "game_settings_tab.h"

#include "profile_pages.h"
#include "widgets.h"

#include <QComboBox>
#include <QHBoxLayout>
#include <QVBoxLayout>

namespace ludoris::desktop {

namespace {

QVBoxLayout* panelLayout(QFrame* panel, int spacing = 8) {
    auto* layout = new QVBoxLayout(panel);
    layout->setContentsMargins(24, 20, 24, 20);
    layout->setSpacing(spacing);
    return layout;
}

// "Name    value · where it is from   [button]"
QHBoxLayout* row(const QString& label, const QString& value, const QString& note = {}) {
    auto* line = new QHBoxLayout;
    line->setSpacing(14);
    auto* name = makeLabel(label, "secondary");
    name->setFixedWidth(150);
    line->addWidget(name, 0, Qt::AlignTop);
    auto* words = new QVBoxLayout;
    words->setSpacing(2);
    words->addWidget(makeLabel(value, {}, true));
    if (!note.isEmpty()) words->addWidget(makeLabel(note, "note", true));
    line->addLayout(words, 1);
    return line;
}

}  // namespace

SettingsTabPage::SettingsTabPage(AppController& controller, QWidget* parent) : Page(tr("Settings"), parent), controller_(controller) {}

void SettingsTabPage::open(const GameId& game) {
    game_ = game;
    (void)begin({});
    const auto tab = application::loadGameSettingsTab(controller_.store(), game);
    if (!tab) {
        setStatus(qs(tab.error().userMessage));
        return;
    }
    show(tab.value());
    emit loaded();
}

void SettingsTabPage::show(const application::GameSettingsTab& tab) {
    const auto button = [](QHBoxLayout* line, const QString& text) {
        auto* b = makeButton(text, {});
        line->addWidget(b, 0, Qt::AlignTop);
        return b;
    };

    // ---- profile ----
    auto* profile = makePanel();
    auto* layout = panelLayout(profile, 14);
    layout->addWidget(makeLabel(tr("Profile"), "h2"));
    auto* name = row(tr("Name"), qs(tab.name), qs(tab.nameSource));
    connect(button(name, tr("Rename\xE2\x80\xA6")), &QPushButton::clicked, this, &SettingsTabPage::renameRequested);
    layout->addLayout(name);

    auto* launcher = row(tr("Launcher"), qs(tab.launcherText), qs(tab.launcherSource));
    auto* pick = new QComboBox;
    pick->setAccessibleName(tr("Launcher"));
    pick->addItem(tr("Change\xE2\x80\xA6"), QString());
    for (const auto& [id, label] : tab.launchers) pick->addItem(qs(label), qs(id));
    connect(pick, &QComboBox::activated, this, [this, pick](int index) {
        const QString id = pick->itemData(index).toString();
        if (id.isEmpty()) return;
        const auto saved = application::chooseLauncher(controller_.store(), *game_, id.toStdString());
        if (!saved) return setStatus(qs(saved.error().userMessage));
        open(*game_);
        emit changed();
    });
    launcher->addWidget(pick, 0, Qt::AlignTop);
    layout->addLayout(launcher);

    auto* program = row(tr("Program"), tab.programPath.empty() ? tr("The path was not saved") : qs(tab.programPath),
                        tab.missing ? tr("The file is missing.")
                        : tab.rememberPath ? tr("The path is remembered.") : tr("Only the file is remembered, not where it is."));
    connect(button(program, tr("Locate\xE2\x80\xA6")), &QPushButton::clicked, this, &SettingsTabPage::locateRequested);
    layout->addLayout(program);

    auto* artwork = row(tr("Picture"), tab.hasArtwork ? tr("Set") : tr("None"), qs(tab.artworkSource));
    connect(button(artwork, tr("Choose\xE2\x80\xA6")), &QPushButton::clicked, this, &SettingsTabPage::artworkRequested);
    if (tab.hasArtwork)
        connect(button(artwork, tr("Remove")), &QPushButton::clicked, this, &SettingsTabPage::artworkRemovalRequested);
    layout->addLayout(artwork);
    body()->addWidget(profile);

    // ---- anti-cheat and monitoring ----
    auto* monitoring = makePanel();
    auto* watch = panelLayout(monitoring, 10);
    watch->addWidget(makeLabel(tr("Anti-cheat and monitoring"), "h2"));
    if (!tab.products.empty()) {
        QStringList names;
        for (const auto& product : tab.products) names << qs(product);
        watch->addWidget(makeLabel(tr("Found: %1").arg(names.join(", ")), {}, true));
    }
    watch->addWidget(makeLabel(qs(tab.protectionText), "secondary", true));
    if (tab.careful) {
        auto* line = new QHBoxLayout;
        line->setSpacing(14);
        auto* toggle = new ToggleSwitch(tr("Show the in-game readout for this game"));
        toggle->setChecked(tab.readoutAllowed);
        line->addWidget(toggle);
        line->addWidget(makeLabel(tr("Show the in-game readout for this game. It is a window of its own over the game; some "
                                     "anti-cheat systems may object to any window over a game, so it stays off unless you "
                                     "turn it on."),
                                  "secondary", true),
                        1);
        connect(toggle, &QAbstractButton::toggled, this, [this](bool on) {
            const auto saved = application::allowReadoutInCareful(controller_.store(), *game_, on);
            if (!saved) setStatus(qs(saved.error().userMessage));
            else emit changed();
        });
        watch->addLayout(line);
    }
    body()->addWidget(monitoring);

    // ---- the game's settings ----
    auto* settings = makePanel();
    auto* now = panelLayout(settings, 8);
    now->addWidget(makeLabel(tr("Settings now"), "h2"));
    auto* panel = new SettingsNowPanel(controller_);
    panel->setMinimumHeight(320);
    now->addWidget(panel);
    body()->addWidget(settings);
    panel->setGame(game_);
    body()->addStretch();
}

}  // namespace ludoris::desktop
