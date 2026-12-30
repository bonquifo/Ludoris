#include "page.h"

#include "widgets.h"

#include <QHBoxLayout>
#include <QScrollArea>
#include <QVBoxLayout>

namespace ludoris::desktop {

QString qs(const std::string& text) { return QString::fromStdString(text); }

Page::Page(const QString& title, QWidget* parent) : QWidget(parent) {
    setObjectName("page");
    setAttribute(Qt::WA_StyledBackground);
    auto* outer = new QVBoxLayout(this);
    outer_ = outer;
    outer->setContentsMargins(32, 27, 32, 0);
    outer->setSpacing(14);

    auto* heading = new QHBoxLayout;
    heading->setSpacing(15);
    auto* titles = new QVBoxLayout;
    titles->setSpacing(2);
    title_ = makeLabel(title, "h1");
    titles->addWidget(title_);
    subtitle_ = new ElidedLabel({}, "secondary");
    titles->addWidget(subtitle_);
    heading->addLayout(titles, 1);
    actions_ = new QHBoxLayout;
    actions_->setSpacing(15);
    heading->addLayout(actions_);
    outer->addLayout(heading);

    status_ = makeLabel({}, "secondary", true);
    status_->hide();
    outer->addWidget(status_);

    auto* scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto* content = new QWidget;
    content->setObjectName("bare");
    body_ = new QVBoxLayout(content);
    body_->setContentsMargins(0, 4, 0, 20);
    body_->setSpacing(18);
    scroll->setWidget(content);
    scroll->viewport()->setAutoFillBackground(false);
    outer->addWidget(scroll, 1);
}

quint64 Page::begin(const QString& message) {
    clearLayout(body_);
    clearLayout(actions_);
    setSubtitle({});
    setStatus(message);
    return ++ticket_;
}

void Page::setStatus(const QString& message) {
    status_->setText(message);
    status_->setVisible(!message.isEmpty());
}

void Page::setEmbedded(bool embedded) {
    embedded_ = embedded;
    outer_->setContentsMargins(embedded ? 0 : 32, embedded ? 0 : 27, embedded ? 0 : 32, 0);
    title_->setVisible(!embedded);
    subtitle_->setVisible(!embedded);
}

void Page::setTitle(const QString& title) { title_->setText(title); }

void Page::setSubtitle(const QString& subtitle) {
    subtitle_->setText(subtitle);
    subtitle_->setToolTip(subtitle);
}

void Page::addAction(const QString& text, const QString& variant, const QString& icon, const Destination& destination) {
    auto* button = makeButton(text, variant, icon);
    button->setMinimumWidth(0);
    connect(button, &QPushButton::clicked, this, [this, destination] { emit navigate(destination); });
    actions_->addWidget(button, 0, Qt::AlignVCenter);
}

QWidget* Page::link(const QString& text, const Destination& destination) {
    auto* button = makeButton(text + QStringLiteral("  \u2192"), "link");
    connect(button, &QPushButton::clicked, this, [this, destination] { emit navigate(destination); });
    button->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Maximum);
    return button;
}

void Page::showEmpty(const QString& heading, const QString& text, const QString& action, const Destination& destination) {
    setStatus({});
    auto* panel = makePanel();
    auto* layout = new QVBoxLayout(panel);
    layout->setContentsMargins(29, 26, 29, 26);
    layout->setSpacing(12);
    layout->addWidget(makeLabel(heading, "title"));
    layout->addWidget(makeLabel(text, "secondary", true));
    auto* button = makeButton(action, "primary");
    button->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
    connect(button, &QPushButton::clicked, this, [this, destination] { emit navigate(destination); });
    layout->addWidget(button);
    body_->addWidget(panel);
    body_->addStretch();
}

}  // namespace ludoris::desktop
