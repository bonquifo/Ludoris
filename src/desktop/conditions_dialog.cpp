#include "conditions_dialog.h"

#include "widgets.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLineEdit>
#include <QScreen>
#include <QSpinBox>
#include <QVBoxLayout>

#include <cmath>

namespace ludoris::desktop {

namespace {

template <class T>
void choose(QComboBox* box, const std::optional<T>& value) {
    if (!value) return;
    const int at = box->findData(static_cast<int>(*value));
    if (at >= 0) box->setCurrentIndex(at);
}

QSpinBox* number(int maximum, const QString& none, const QString& suffix) {
    auto* box = new QSpinBox;
    box->setButtonSymbols(QAbstractSpinBox::NoButtons);   // typed, or stepped with the arrow keys
    box->setRange(0, maximum);
    box->setSpecialValueText(none);
    box->setSuffix(suffix);
    return box;
}

// An unchanged value keeps where it came from; anything else was entered by the player.
template <class T>
Sourced<T> sourced(const std::optional<T>& value, const Sourced<T>& before) {
    if (!value) return {};
    if (before.value == value) return before;
    return {value, ValueSource::Manual};
}

}  // namespace

ConditionsDialog::ConditionsDialog(const TestConditions& c, QWidget* parent) : QDialog(parent), original_(c) {
    setObjectName("page");
    setWindowTitle(tr("Test conditions"));
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(24, 20, 24, 20);
    layout->setSpacing(12);
    layout->addWidget(makeLabel(tr("Test conditions"), "title"));
    layout->addWidget(makeLabel(tr("Enter what the game is set to. Ludoris cannot read these from the game. Leave anything you are "
                                   "not sure of as \xE2\x80\x9CNot stated\xE2\x80\x9D."), "secondary", true));
    auto* form = new QFormLayout;
    form->setHorizontalSpacing(18);
    form->setVerticalSpacing(8);
    const auto combo = [](std::initializer_list<std::pair<QString, int>> items) {
        auto* box = new QComboBox;
        box->addItem(tr("Not stated"), -1);
        for (const auto& [text, value] : items) box->addItem(text, value);
        return box;
    };

    resolution_ = new QComboBox;
    resolution_->addItem(tr("Not stated"), QSize());
    for (const QSize size : {QSize(1280, 720), QSize(1920, 1080), QSize(2560, 1080), QSize(2560, 1440), QSize(3440, 1440),
                             QSize(3840, 2160), QSize(5120, 1440)})
        resolution_->addItem(QStringLiteral("%1 \u00D7 %2").arg(size.width()).arg(size.height()), size);
    if (c.width.value && c.height.value) {
        const QSize current(*c.width.value, *c.height.value);
        int at = resolution_->findData(current);
        if (at < 0) {
            resolution_->addItem(QStringLiteral("%1 \u00D7 %2").arg(current.width()).arg(current.height()), current);
            at = resolution_->count() - 1;
        }
        resolution_->setCurrentIndex(at);
    }
    preset_ = new QLineEdit(c.qualityPreset.value ? QString::fromStdString(*c.qualityPreset.value) : QString());
    preset_->setPlaceholderText(tr("Not stated (for example High)"));
    preset_->setMaxLength(64);
    scale_ = number(400, tr("Not stated"), QStringLiteral(" %"));
    if (c.renderScale.value) scale_->setValue(static_cast<int>(std::lround(*c.renderScale.value * 100)));
    upscaler_ = combo({{tr("Native"), static_cast<int>(UpscalerMode::Native)},
                       {tr("DLSS Ultra Quality"), static_cast<int>(UpscalerMode::DlssUltraQuality)},
                       {tr("DLSS Quality"), static_cast<int>(UpscalerMode::DlssQuality)},
                       {tr("DLSS Balanced"), static_cast<int>(UpscalerMode::DlssBalanced)},
                       {tr("DLSS Performance"), static_cast<int>(UpscalerMode::DlssPerformance)},
                       {tr("DLSS Ultra Performance"), static_cast<int>(UpscalerMode::DlssUltraPerformance)},
                       {tr("DLAA"), static_cast<int>(UpscalerMode::DlssDlaa)},
                       {tr("FSR"), static_cast<int>(UpscalerMode::Fsr)},
                       {tr("XeSS"), static_cast<int>(UpscalerMode::Xess)},
                       {tr("Other"), static_cast<int>(UpscalerMode::Other)}});
    choose(upscaler_, c.upscaler.value);
    frameGeneration_ = combo({{tr("Off"), static_cast<int>(OnOffUnknown::Off)}, {tr("On"), static_cast<int>(OnOffUnknown::On)}});
    choose(frameGeneration_, c.frameGeneration.value);
    rayTracing_ = combo({{tr("Off"), static_cast<int>(RayTracingMode::Off)},
                         {tr("On"), static_cast<int>(RayTracingMode::On)},
                         {tr("Path tracing"), static_cast<int>(RayTracingMode::PathTracing)}});
    choose(rayTracing_, c.rayTracing.value);
    cap_ = combo({{tr("No limit"), static_cast<int>(CapMode::Uncapped)}, {tr("Limited"), static_cast<int>(CapMode::Capped)}});
    if (c.capMode != CapMode::Unknown) choose(cap_, std::optional<CapMode>(c.capMode));
    capFps_ = number(1000, tr("Not stated"), tr(" FPS"));
    if (c.fpsCap.value) capFps_->setValue(*c.fpsCap.value);
    const auto capEnabled = [this] { capFps_->setEnabled(cap_->currentData().toInt() == static_cast<int>(CapMode::Capped)); };
    connect(cap_, &QComboBox::currentIndexChanged, this, capEnabled);
    capEnabled();
    vsync_ = combo({{tr("Off"), static_cast<int>(OnOffUnknown::Off)}, {tr("On"), static_cast<int>(OnOffUnknown::On)}});
    choose(vsync_, c.vsync.value);
    route_ = new QLineEdit(QString::fromStdString(c.routeId));
    route_->setPlaceholderText(tr("The route you will repeat, for example City center"));
    route_->setMaxLength(128);
    target_ = number(1000, tr("None"), tr(" FPS"));
    if (c.targetFps) target_->setValue(static_cast<int>(std::lround(*c.targetFps)));
    warmup_ = number(3600, tr("None"), tr(" s"));
    warmup_->setValue(static_cast<int>(std::lround(c.warmupSeconds)));

    const std::pair<QString, QWidget*> rows[] = {
        {tr("Resolution"), resolution_},   {tr("Quality preset"), preset_},        {tr("Render scale"), scale_},
        {tr("Upscaling"), upscaler_},      {tr("Frame generation"), frameGeneration_}, {tr("Ray tracing"), rayTracing_},
        {tr("Frame limit"), cap_},         {tr("Limit at"), capFps_},              {tr("VSync"), vsync_},
        {tr("Route"), route_},             {tr("Target"), target_},                {tr("Skip at the start"), warmup_}};
    for (const auto& [name, field] : rows) {
        field->setAccessibleName(name);
        field->setMinimumWidth(320);
        form->addRow(name, field);
    }
    layout->addLayout(form);
    problem_ = makeLabel({}, "error", true);
    problem_->hide();
    layout->addWidget(problem_);
    auto* buttons = new QDialogButtonBox;
    auto* save = makeButton(tr("Use these"), "primary");
    buttons->addButton(save, QDialogButtonBox::AcceptRole);
    buttons->addButton(makeButton(tr("Cancel")), QDialogButtonBox::RejectRole);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);
}

TestConditions ConditionsDialog::conditions() const {
    TestConditions c = original_;
    const QSize size = resolution_->currentData().toSize();
    const bool sized = size.width() > 0;
    c.width = sourced<int>(sized ? std::optional<int>(size.width()) : std::nullopt, original_.width);
    c.height = sourced<int>(sized ? std::optional<int>(size.height()) : std::nullopt, original_.height);
    const std::string preset = preset_->text().trimmed().toStdString();
    c.qualityPreset = sourced<std::string>(preset.empty() ? std::nullopt : std::optional(preset), original_.qualityPreset);
    c.renderScale = sourced<double>(scale_->value() ? std::optional(scale_->value() / 100.0) : std::nullopt, original_.renderScale);
    const auto picked = [](const QComboBox* box) -> std::optional<int> {
        const int value = box->currentData().toInt();
        return value < 0 ? std::nullopt : std::optional(value);
    };
    const auto as = [&](const QComboBox* box, auto tag) {
        using T = decltype(tag);
        const auto value = picked(box);
        return value ? std::optional<T>(static_cast<T>(*value)) : std::optional<T>();
    };
    c.upscaler = sourced(as(upscaler_, UpscalerMode{}), original_.upscaler);
    c.frameGeneration = sourced(as(frameGeneration_, OnOffUnknown{}), original_.frameGeneration);
    c.rayTracing = sourced(as(rayTracing_, RayTracingMode{}), original_.rayTracing);
    c.vsync = sourced(as(vsync_, OnOffUnknown{}), original_.vsync);
    c.capMode = as(cap_, CapMode{}).value_or(CapMode::Unknown);
    c.fpsCap = sourced<int>(c.capMode == CapMode::Capped && capFps_->value() ? std::optional(capFps_->value()) : std::nullopt,
                            original_.fpsCap);
    c.routeId = route_->text().trimmed().toStdString();
    c.targetFps = target_->value() ? std::optional<double>(target_->value()) : std::nullopt;
    c.warmupSeconds = warmup_->value();
    return c;
}

void ConditionsDialog::accept() {
    if (const auto status = validateConditions(conditions()); !status) {
        const auto issues = conditionsIssues(conditions());
        problem_->setText(issues.empty() ? QString::fromStdString(status.error().userMessage)
                                         : QString::fromStdString(issues.front()));
        problem_->show();
        return;
    }
    QDialog::accept();
}

}  // namespace ludoris::desktop
