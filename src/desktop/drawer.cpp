#include "drawer.h"

#include "application/format.h"
#include "library_delegates.h"
#include "platform/text.h"
#include "storage/profile_service.h"
#include "theme.h"
#include "widgets.h"

#include <QFileDialog>
#include <QFrame>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QMessageBox>
#include <QPainter>
#include <QVBoxLayout>

namespace ludoris::desktop {

namespace {

class Cover : public QWidget {
public:
    explicit Cover(const application::GameCard& game) : game_(game) { setFixedHeight(206); }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter painter(this);
        paintCover(painter, rect(), game_, 9);
    }

private:
    const application::GameCard& game_;
};

}  // namespace

Drawer::Drawer(AppController& controller, QWidget* host) : QWidget(host), controller_(controller) {
    host->installEventFilter(this);
    setAccessibleName(tr("Game overview"));

    panel_ = new QFrame(this);
    panel_->setObjectName("drawer");
    panel_->setFixedWidth(410);
    auto* layout = new QVBoxLayout(panel_);
    layout->setContentsMargins(24, 20, 24, 24);
    layout->setSpacing(0);

    auto* top = new QHBoxLayout;
    top->addWidget(makeLabel(tr("GAME OVERVIEW"), "eyebrow"));
    top->addStretch();
    close_ = makeButton({}, "ghost", "close");
    close_->setAccessibleName(tr("Close game overview"));
    close_->setToolTip(tr("Close (Esc)"));
    connect(close_, &QPushButton::clicked, this, &Drawer::close);
    top->addWidget(close_);
    layout->addLayout(top);
    layout->addSpacing(16);

    cover_ = new Cover(game_);
    layout->addWidget(cover_);
    layout->addSpacing(20);
    title_ = makeLabel({}, "title", true);
    layout->addWidget(title_);
    executable_ = makeLabel({}, "note", true);
    layout->addWidget(executable_);
    layout->addSpacing(16);
    rows_ = new QVBoxLayout;
    rows_->setSpacing(0);
    layout->addLayout(rows_);
    layout->addSpacing(16);

    auto* profile = makeButton(tr("Game profile"), "primary", "file");
    connect(profile, &QPushButton::clicked, this, &Drawer::profileRequested);
    layout->addWidget(profile);
    layout->addSpacing(10);
    auto* artwork = makeButton(tr("Choose artwork\xE2\x80\xA6"), {}, "folder");
    connect(artwork, &QPushButton::clicked, this, &Drawer::chooseArtwork);
    layout->addWidget(artwork);
    layout->addSpacing(10);
    auto* remove = makeButton(tr("Remove from library\xE2\x80\xA6"), {}, "close");
    connect(remove, &QPushButton::clicked, this, &Drawer::removeGame);
    layout->addWidget(remove);
    error_ = makeLabel({}, "error", true);
    error_->hide();
    layout->addSpacing(10);
    layout->addWidget(error_);
    layout->addStretch();
    hide();
}

void Drawer::open(const application::GameCard& game) {
    game_ = game;
    fill();
    setGeometry(parentWidget()->rect());
    raise();
    show();
    close_->setFocus(Qt::OtherFocusReason);
}

void Drawer::close() {
    if (isHidden()) return;
    hide();
    emit closed(game_.id);
}

void Drawer::addRow(const QString& label, const QString& value) {
    auto* row = new QWidget;
    auto* line = new QHBoxLayout(row);
    line->setContentsMargins(0, 14, 0, 14);
    line->addWidget(makeLabel(label, "secondary"));
    line->addStretch();
    line->addWidget(makeLabel(value));
    row->setAccessibleName(label + ": " + value);
    rows_->addWidget(row);
    rows_->addWidget(makeRule());
}

void Drawer::fill() {
    title_->setText(QString::fromStdString(game_.name));
    executable_->setText(game_.executable.empty() ? tr("The program path was not saved") : QString::fromStdString(game_.executable));
    error_->hide();
    clearLayout(rows_);
    const auto text = [](const std::string& s) { return QString::fromStdString(s); };
    const QString dash = QString::fromUtf8(application::kDash);
    addRow(tr("Profile"), QString::fromLatin1(application::statusText(game_.status)));
    addRow(tr("Last capture"),
           game_.latest ? text(game_.latest->when + application::kDot + game_.latest->length) : tr("No captures"));
    addRow(tr("Settings"), game_.latest && !game_.latest->settings.empty() ? text(game_.latest->settings) : dash);
    addRow(tr("Avg FPS / 1% low"),
           text(application::number(game_.avgFps)) + " / " + text(application::number(game_.onePercentLowFps)));
    cover_->update();
}

void Drawer::chooseArtwork() {
    const QString file = QFileDialog::getOpenFileName(window(), tr("Choose artwork for this game"), {},
                                                      tr("Images (*.png *.jpg *.jpeg)"));
    if (file.isEmpty()) return;
    storage::ProfileService profiles(controller_.store());
    const auto result = profiles.setArtwork(game_.id, std::filesystem::path(file.toStdWString()));
    if (!result) {
        error_->setText(QString::fromStdString(result.error().userMessage));
        error_->show();
        return;
    }
    const auto card = application::loadCard(controller_.store(), game_.id, application::systemNow());
    if (card) {
        game_ = card.value();
        fill();
    }
    emit libraryChanged();
}

void Drawer::removeGame() {
    QMessageBox box(window());
    box.setWindowTitle(tr("Remove from library"));
    box.setText(tr("Remove %1 from your library?").arg(QString::fromStdString(game_.name)));
    box.setInformativeText(tr("The game itself is not touched. Recorded reports can be kept, or deleted with the profile."));
    box.setTextFormat(Qt::PlainText);
    auto* keep = box.addButton(game_.reportCount > 0 ? tr("Remove, keep reports") : tr("Remove"), QMessageBox::AcceptRole);
    QPushButton* all = game_.reportCount > 0 ? box.addButton(tr("Delete profile and reports"), QMessageBox::DestructiveRole)
                                             : nullptr;
    auto* cancel = box.addButton(QMessageBox::Cancel);
    box.setDefaultButton(cancel);
    box.exec();
    if (box.clickedButton() != keep && (!all || box.clickedButton() != all)) return;
    storage::ProfileService profiles(controller_.store());
    const auto result = profiles.remove(game_.id, box.clickedButton() == keep ? Retention::KeepReports : Retention::DeleteAll);
    if (!result) {
        error_->setText(QString::fromStdString(result.error().userMessage));
        error_->show();
        return;
    }
    emit libraryChanged();
    close();
}

bool Drawer::eventFilter(QObject* watched, QEvent* event) {
    if (watched == parentWidget() && event->type() == QEvent::Resize) setGeometry(parentWidget()->rect());
    return QWidget::eventFilter(watched, event);
}

void Drawer::resizeEvent(QResizeEvent*) { panel_->setGeometry(width() - panel_->width(), 0, panel_->width(), height()); }

void Drawer::paintEvent(QPaintEvent*) {
    QPainter painter(this);
    painter.fillRect(rect(), QColor(8, 11, 14, 191));
}

void Drawer::mousePressEvent(QMouseEvent* event) {
    if (!panel_->geometry().contains(event->position().toPoint())) close();
}

void Drawer::keyPressEvent(QKeyEvent* event) {
    if (event->key() == Qt::Key_Escape) close();
    else QWidget::keyPressEvent(event);
}

// Keeps Tab inside the panel while it is open.
bool Drawer::focusNextPrevChild(bool next) {
    QList<QWidget*> chain;
    for (auto* child : panel_->findChildren<QWidget*>())
        if (child->isEnabled() && child->isVisible() && (child->focusPolicy() & Qt::TabFocus)) chain.append(child);
    if (chain.isEmpty()) return true;
    const auto at = chain.indexOf(focusWidget());
    const auto to = at < 0 ? 0 : (at + (next ? 1 : chain.size() - 1)) % chain.size();
    chain[to]->setFocus(next ? Qt::TabFocusReason : Qt::BacktabFocusReason);
    return true;
}

}  // namespace ludoris::desktop
