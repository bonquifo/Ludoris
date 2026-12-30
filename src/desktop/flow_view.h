#pragma once
// How work moved through the PC, over one recording or all of them: the 3D drawing with pulses along its cables and
// marks on its parts, the same figures as text beside it, and for one recording a timeline to look at any stretch.
#include "app_controller.h"
#include "application/flow.h"
#include "application/game_analysis.h"
#include "page.h"

#include <QWidget>

#include <optional>

class QComboBox;
class QLabel;
class QPushButton;
class QScrollArea;
class QTimer;
class QVBoxLayout;

namespace ludoris::desktop {

namespace pc3d {
class PcView;
}

// The frame time of each second of one recording, with the stretch being looked at; dragging picks another.
class FlowStrip : public QWidget {
    Q_OBJECT
public:
    explicit FlowStrip(QWidget* parent = nullptr);
    void set(std::vector<application::FlowSecond> series, std::vector<std::pair<double, double>> intervals);
    void setCursorSecond(int second);   // while playing; -1 for none
    QSize minimumSizeHint() const override { return {320, 64}; }

signals:
    void rangeChosen(double fromSeconds, double toSeconds);

protected:
    void paintEvent(QPaintEvent*) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;

private:
    double secondsAt(double x) const;

    std::vector<application::FlowSecond> series_;
    std::vector<std::pair<double, double>> intervals_;
    int cursor_ = -1;
    std::optional<double> from_, to_;   // while dragging, or a keyboard selection
};

class FlowPanel : public QWidget {
    Q_OBJECT
public:
    explicit FlowPanel(AppController& controller, QWidget* parent = nullptr);

    // One recording, over the given stretch.
    void showRecording(const SessionId& session, const application::FlowWindow& window = {});
    // Every recording of the chosen setup added together.
    void showGame(const GameId& game, const analysis::game::SetupChoice& setup);
    // On the Overview: "All recordings" or one of them ({shown name, session}).
    void setSources(const std::vector<std::pair<QString, SessionId>>& recordings);
    void selectSource(const SessionId& session);
    bool loading() const { return loading_; }
    // Shows these figures as they are (used to look at cases that this PC does not produce).
    void showForInspection(application::FlowView view);

signals:
    void navigate(const ludoris::desktop::Destination& destination);
    void loaded();

private:
    void load();
    void showWithoutDrawing();            // Direct3D 11 could not start
    void show(const application::FlowView& view);
    void draw();                          // the drawing and its marks, from view_
    void describe();                      // the text column
    void openFindings();
    void focusFinding();
    void play(bool on);
    void playStep();

    AppController& controller_;
    std::optional<SessionId> session_;
    std::optional<GameId> game_;
    analysis::game::SetupChoice setup_;
    application::FlowWindow window_;
    std::optional<application::FlowView> view_;
    quint64 generation_ = 0;
    bool loading_ = false;
    bool power_ = false;
    bool focused_ = false;                // the camera is on the part a finding is about
    int playing_ = -1;                    // the second being played; -1 when not playing

    QLabel* pace_ = nullptr;
    QLabel* status_ = nullptr;
    QComboBox* stretch_ = nullptr;
    QComboBox* source_ = nullptr;
    std::vector<SessionId> sources_;
    std::optional<GameId> pooledGame_;    // what "All recordings" goes back to
    QPushButton* dataButton_ = nullptr;
    QPushButton* powerButton_ = nullptr;
    pc3d::PcView* drawing_ = nullptr;
    QScrollArea* narrative_ = nullptr;
    QWidget* timeline_ = nullptr;
    FlowStrip* strip_ = nullptr;
    QPushButton* playButton_ = nullptr;
    QTimer* step_ = nullptr;
};

}  // namespace ludoris::desktop
