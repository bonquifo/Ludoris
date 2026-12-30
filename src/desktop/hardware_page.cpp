#include "hardware_page.h"

#include "desktop/pc3d/pc_view.h"
#include "platform/text.h"
#include "storage/profile_service.h"
#include "theme.h"
#include "widgets.h"

#include <QButtonGroup>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QScrollArea>
#include <QVBoxLayout>

namespace ludoris::desktop {

namespace {

QString text(const std::string& value) { return QString::fromStdString(value); }

struct HardwareLoad {
    std::optional<application::HardwareView> view;
    std::optional<application::PcModel> model;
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
        if (!label.empty()) {
            row->addWidget(makeLabel(text(label), "secondary"));
            row->addStretch();
            row->addWidget(makeLabel(text(value)));
        } else {
            row->addWidget(makeLabel(text(value), "secondary", true), 1);
        }
        layout->addLayout(row);
        spoken << text(label) + " " + text(value);
    }
    layout->addStretch();
    panel->setAccessibleName(spoken.join(". "));
    return panel;
}

// The card of one part of the drawing, when the list view has no card for it.
application::HardwareCard partCard(const application::PcComponent& part) {
    using application::PcKind;
    application::HardwareCard card;
    switch (part.kind) {
        case PcKind::Board: card.icon = "layers"; card.kind = "MAINBOARD"; break;
        case PcKind::Processor: card.icon = "chip"; card.kind = "PROCESSOR"; break;
        case PcKind::MemorySlot: card.icon = "ram"; card.kind = "MEMORY SLOT"; break;
        case PcKind::Graphics: card.icon = "gpu"; card.kind = "GRAPHICS"; break;
        case PcKind::Drive: card.icon = "disk"; card.kind = "DRIVE"; break;
        case PcKind::Display: card.icon = "pc"; card.kind = "SCREEN"; break;
        case PcKind::PowerSupply: card.icon = "layers"; card.kind = "POWER SUPPLY"; break;
    }
    card.title = part.title;
    card.tag = part.usedForRecording ? "Recorded from" : part.holdsGame ? "Holds this game" : part.integrated ? "Built in"
               : part.empty ? "Empty" : "Detected";
    card.highlight = part.usedForRecording || part.holdsGame;
    for (const auto& line : part.lines) card.rows.emplace_back("", line);
    return card;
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

    auto* segmented = new QFrame;
    segmented->setObjectName("segmented");
    segmented->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Maximum);
    auto* choices = new QHBoxLayout(segmented);
    choices->setContentsMargins(3, 3, 3, 3);
    choices->setSpacing(2);
    drawingButton_ = makeButton(tr("3D"), "segment");
    listButton_ = makeButton(tr("List"), "segment");
    drawingButton_->setAccessibleName(tr("Show as a 3D drawing"));
    listButton_->setAccessibleName(tr("Show as a list"));
    auto* pair = new QButtonGroup(this);
    for (auto* button : {drawingButton_, listButton_}) {
        button->setCheckable(true);
        pair->addButton(button);
        choices->addWidget(button);
    }
    connect(drawingButton_, &QPushButton::clicked, this, [this] { showList(false); });
    connect(listButton_, &QPushButton::clicked, this, [this] { showList(true); });
    auto* switchRow = new QHBoxLayout;
    switchRow->setSpacing(14);
    switchRow->addWidget(segmented);
    unavailable_ = makeLabel(tr("The 3D view needs Direct3D 11"), "note");
    unavailable_->hide();
    switchRow->addWidget(unavailable_);
    switchRow->addStretch();
    page->addLayout(switchRow);

    // The drawing, and beside it what is known about the chosen part.
    drawingRow_ = new QWidget;
    drawingRow_->setObjectName("bare");
    auto* row = new QHBoxLayout(drawingRow_);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(18);
    drawing_ = new pc3d::PcView;
    drawing_->setMinimumSize(420, 440);
    row->addWidget(drawing_, 1);
    auto* side = new QWidget;
    side->setObjectName("bare");
    side->setFixedWidth(300);
    detail_ = new QVBoxLayout(side);
    detail_->setContentsMargins(0, 0, 0, 0);
    detail_->setSpacing(8);
    row->addWidget(side);
    page->addWidget(drawingRow_, 1);
    connect(drawing_, &pc3d::PcView::partChosen, this, &HardwarePage::showPart);
    connect(drawing_, &pc3d::PcView::failed, this, [this] {
        drawingFailed_ = true;
        applyLayout();
    });

    listPart_ = new QWidget;
    listPart_->setObjectName("bare");
    cards_ = new QGridLayout(listPart_);
    cards_->setContentsMargins(0, 0, 0, 0);
    cards_->setSpacing(18);
    cards_->setColumnStretch(0, 1);
    cards_->setColumnStretch(1, 1);
    page->addWidget(listPart_);
    page->addStretch();

    others_ = makeLabel({}, "note", true);
    page->addWidget(others_);
    auto* footer = new QHBoxLayout;
    footer->addWidget(makeLabel(tr("Snapshot taken on request \xC2\xB7 Live sensor polling is off."), "note"), 1);
    auto* compare = makeButton(tr("Compare configurations") + QStringLiteral("  \u2192"), "link");
    connect(compare, &QPushButton::clicked, this, &HardwarePage::compareRequested);
    footer->addWidget(compare);
    page->addLayout(footer);
    applyLayout();
}

void HardwarePage::showList(bool list) {
    controller_.setPreference("ui.hardware_view", list ? "list" : "3d");
    applyLayout();
}

void HardwarePage::applyLayout() {
    const bool list = drawingFailed_ || controller_.preference("ui.hardware_view", "3d") == "list";
    drawingButton_->setEnabled(!drawingFailed_);
    (list ? listButton_ : drawingButton_)->setChecked(true);
    unavailable_->setVisible(drawingFailed_);
    drawingRow_->setVisible(!list);
    listPart_->setVisible(list);
}

void HardwarePage::showPart(const QString& id) {
    clearLayout(detail_);
    const application::PcComponent* part = model_ && !id.isEmpty() ? model_->find(id.toStdString()) : nullptr;
    if (!part) {
        detail_->addWidget(makeLabel(tr("Choose a part to see what is known about it."), "secondary", true));
        detail_->addWidget(makeLabel(tr("Drag to turn, scroll to zoom, double-click to reset. Tab steps through the parts."),
                                     "note", true));
        detail_->addStretch();
        return;
    }
    // The list's own card where it describes this very part.
    const application::HardwareCard* listed = nullptr;
    if (view_) {
        const char* icon = nullptr;
        if (part->kind == application::PcKind::Processor) icon = "chip";
        else if (part->kind == application::PcKind::Graphics && part->usedForRecording) icon = "gpu";
        else if (part->kind == application::PcKind::MemorySlot && !part->empty) icon = "ram";
        else if (part->kind == application::PcKind::Drive && part->holdsGame) icon = "disk";
        for (const auto& card : view_->cards)
            if (icon && card.icon == icon) listed = &card;
    }
    detail_->addWidget(makeCard(listed ? *listed : partCard(*part)));
    if (!part->warning.empty()) {
        auto* warning = makeLabel(text(part->warning), "secondary", true);
        warning->setStyleSheet("color:" + theme::kOrange.name());
        detail_->addWidget(warning);
    }
    if (!part->reason.empty()) detail_->addWidget(makeLabel(text(part->reason), "note", true));
    if (!part->source.empty()) detail_->addWidget(makeLabel(tr("Source: %1").arg(text(part->source)), "note", true));
    detail_->addStretch();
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
            if (snapshot) {
                load.view = application::buildHardwareView(snapshot.value(), options.selectedAdapterKey,
                                                           options.gameExecutablePath.has_value());
                // The drawing shows every drive; with a game chosen the snapshot above holds only that game's.
                std::optional<std::string> game_path;
                if (options.gameExecutablePath) game_path = pathToUtf8(*options.gameExecutablePath);
                inventory::SnapshotOptions whole = options;
                whole.gameExecutablePath.reset();
                const auto all = game_path ? controller->hardware()->snapshot(whole) : snapshot;
                load.model = application::buildPcModel(all ? all.value() : snapshot.value(), game_path);
            } else {
                load.error = snapshot.error().userMessage;
            }
            return load;
        },
        [this, generation](HardwareLoad load) {
            if (generation != generation_) return;
            refresh_->setEnabled(true);
            status_->setText(text(load.error));
            status_->setVisible(!load.error.empty());
            if (load.model) {
                model_ = std::move(load.model);
                drawing_->setScene(pc3d::buildScene(*model_));
                showPart({});
            }
            if (load.view) {
                view_ = std::move(load.view);
                show(*view_);
            }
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
