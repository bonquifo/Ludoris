#pragma once
// "My hardware" (screen 05). A snapshot is taken when the page is opened or refreshed; nothing is polled.
#include "app_controller.h"
#include "application/pc_model.h"
#include "application/hardware_view.h"

#include <QWidget>

#include <optional>

class QGridLayout;
class QHBoxLayout;
class QLabel;
class QVBoxLayout;
class QPushButton;

namespace ludoris::desktop {

namespace pc3d {
class PcView;
}

class HardwarePage : public QWidget {
    Q_OBJECT
public:
    HardwarePage(AppController& controller, QWidget* parent = nullptr);

    // With a chosen game whose path is saved, storage describes that game's volume.
    void setGame(const std::optional<GameId>& game);
    void reload();

signals:
    void loaded();
    void adapterChosen();
    void estimateRequested();
    void compareRequested();

public:
    pc3d::PcView& drawing() { return *drawing_; }
    void showList(bool list);   // the "3D | List" switch

private:
    void show(const application::HardwareView& view);
    void showPart(const QString& id);   // the panel beside the drawing
    void applyLayout();

    AppController& controller_;
    std::optional<GameId> game_;
    quint64 generation_ = 0;
    QLabel* subtitle_ = nullptr;
    QLabel* status_ = nullptr;
    QLabel* others_ = nullptr;
    QGridLayout* cards_ = nullptr;
    QHBoxLayout* adapters_ = nullptr;
    QPushButton* refresh_ = nullptr;

    pc3d::PcView* drawing_ = nullptr;
    QWidget* drawingRow_ = nullptr;
    QWidget* listPart_ = nullptr;
    QVBoxLayout* detail_ = nullptr;
    QLabel* unavailable_ = nullptr;
    QPushButton* drawingButton_ = nullptr;
    QPushButton* listButton_ = nullptr;
    std::optional<application::HardwareView> view_;
    std::optional<application::PcModel> model_;
    bool drawingFailed_ = false;
};

}  // namespace ludoris::desktop
