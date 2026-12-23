#include "hardware_page.h"

#include "platform/text.h"
#include "storage/profile_service.h"
#include "theme.h"
#include "widgets.h"

#include <QGridLayout>
#include <QHBoxLayout>
#include <QScrollArea>
#include <QVBoxLayout>

namespace ludoris::desktop {

namespace {

QString text(const std::string& value) { return QString::fromStdString(value); }

struct HardwareLoad {
    std::optional<application::HardwareView> view;
    std::string error;
};

QWidget* makeCard(const application::HardwareCard& card) {
    auto* panel = makePanel();
    auto* layout = new QVBoxLayout(panel);
    layout->setContentsMargins(23, 18, 23, 16);
    layout->setSpacing(0);

    auto* top = new QHBoxLayout;
    top->setSpacing(12);
    top->addWidget(makeIcon(text(card.icon), theme::kLime, 22));
    top->addWidget(makeLabel(text(card.kind), "eyebrow"));
    top->addStretch();
    top->addWidget(makeTag(text(card.tag), card.highlight ? "good" : ""));
    layout->addLayout(top);
    layout->addSpacing(14);
    auto* title = new ElidedLabel(text(card.title), "h2");
    layout->addWidget(title);
    layout->addSpacing(6);

    QStringList spoken{text(card.kind).toLower(), text(card.title), text(card.tag)};
    bool first = true;
    for (const auto& [label, value] : card.rows) {
        if (!first) layout->addWidget(makeRule());
        first = false;
        auto* row = new QHBoxLayout;
        row->setContentsMargins(0, 9, 0, 9);
        row->addWidget(makeLabel(text(label), "secondary"));
        row->addStretch();
        row->addWidget(makeLabel(text(value)));
        layout->addLayout(row);
        spoken << text(label) + " " + text(value);
    }
    layout->addStretch();
    panel->setAccessibleName(spoken.join(". "));
    return panel;
}

}  // namespace

HardwarePage::HardwarePage(AppController& controller, QWidget* parent) : QWidget(parent), controller_(controller) {
    setObjectName("page");
    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(32, 27, 32, 0);
    outer->setSpacing(18);

    auto* heading = new QHBoxLayout;
    auto* titles = new QVBoxLayout;
    titles->setSpacing(2);
    titles->addWidget(makeLabel(tr("My hardware"), "h1"));
    subtitle_ = makeLabel({}, "secondary");
    titles->addWidget(subtitle_);
    heading->addLayout(titles, 1);
    refresh_ = makeButton(tr("Take a new snapshot"), {}, "scan");
    connect(refresh_, &QPushButton::clicked, this, &HardwarePage::reload);
    heading->addWidget(refresh_, 0, Qt::AlignVCenter);
    auto* estimate = makeButton(tr("See game estimate"), "primary", "arrow");
    connect(estimate, &QPushButton::clicked, this, &HardwarePage::estimateRequested);
    heading->addWidget(estimate, 0, Qt::AlignVCenter);
    outer->addLayout(heading);

    // Everything under the heading scrolls on a short window.
    auto* scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->viewport()->setAutoFillBackground(false);
    auto* content = new QWidget;
    content->setObjectName("bare");
    auto* page = new QVBoxLayout(content);
    page->setContentsMargins(0, 0, 0, 20);
    page->setSpacing(18);
    scroll->setWidget(content);
    outer->addWidget(scroll, 1);

    status_ = makeLabel({}, "secondary", true);
    page->addWidget(status_);
    adapters_ = new QHBoxLayout;
    adapters_->setSpacing(10);
    page->addLayout(adapters_);

    cards_ = new QGridLayout;
    cards_->setSpacing(18);
    cards_->setColumnStretch(0, 1);
    cards_->setColumnStretch(1, 1);
    page->addLayout(cards_);
    page->addStretch();

    others_ = makeLabel({}, "note", true);
    page->addWidget(others_);
    auto* footer = new QHBoxLayout;
    footer->addWidget(makeLabel(tr("Snapshot taken on request \xC2\xB7 Live sensor polling is off."), "note"), 1);
    auto* compare = makeButton(tr("Compare configurations") + QStringLiteral("  \u2192"), "link");
    connect(compare, &QPushButton::clicked, this, &HardwarePage::compareRequested);
    footer->addWidget(compare);
    page->addLayout(footer);
}

void HardwarePage::setGame(const std::optional<GameId>& game) {
    game_ = game;
    reload();
}

void HardwarePage::reload() {
    const quint64 generation = ++generation_;
    refresh_->setEnabled(false);
    status_->setText(tr("Reading this PC\xE2\x80\x99s hardware\xE2\x80\xA6"));
    status_->show();
    const std::string stored = controller_.preference("hardware.selected_adapter", "");
    AppController* controller = &controller_;
    controller_.run(
        [controller, game = game_, stored] {
            inventory::SnapshotOptions options;
            if (!stored.empty()) options.selectedAdapterKey = stored;
            if (game) {
                storage::ProfileService profiles(controller->store());
                const auto detail = profiles.get(*game);
                if (detail && detail.value().profile.selectedPath)
                    options.gameExecutablePath = pathFromUtf8(*detail.value().profile.selectedPath);
            }
            HardwareLoad load;
            const auto snapshot = controller->hardware()->snapshot(options);
            if (snapshot) load.view = application::buildHardwareView(snapshot.value(), options.selectedAdapterKey,
                                                                     options.gameExecutablePath.has_value());
            else load.error = snapshot.error().userMessage;
            return load;
        },
        [this, generation](HardwareLoad load) {
            if (generation != generation_) return;
            refresh_->setEnabled(true);
            status_->setText(text(load.error));
            status_->setVisible(!load.error.empty());
            if (load.view) show(*load.view);
            emit loaded();
        });
}

void HardwarePage::show(const application::HardwareView& view) {
    subtitle_->setText(text(view.subtitle));
    clearLayout(adapters_);
    if (view.nvidiaAdapters.size() > 1) {
        adapters_->addWidget(makeLabel(tr("Record from:"), "secondary"));
        for (const auto& adapter : view.nvidiaAdapters) {
            auto* button = makeButton(text(adapter.name) + " (" + text(adapter.key).section(':', -2) + ")",
                                      adapter.selected ? "primary" : "");
            connect(button, &QPushButton::clicked, this, [this, key = adapter.key] {
                controller_.setPreference("hardware.selected_adapter", key);
                emit adapterChosen();
                reload();
            });
            adapters_->addWidget(button);
        }
        adapters_->addStretch();
    }
    while (auto* item = cards_->takeAt(0)) {
        if (item->widget()) item->widget()->deleteLater();
        delete item;
    }
    int index = 0;
    for (const auto& card : view.cards) {
        cards_->addWidget(makeCard(card), index / 2, index % 2);
        ++index;
    }
    others_->setText(view.otherAdapters.empty()
                         ? QString()
                         : tr("Also in this PC, not recorded from: %1.").arg(text(view.otherAdapters)));
    others_->setVisible(!view.otherAdapters.empty());
}

}  // namespace ludoris::desktop
