#pragma once
// Draws a scene of the PC with Direct3D 11 through Qt's RHI: lit solids, outlines, labels and tooltips, orbit by mouse
// and keyboard, picking, and pulses along the cables in the flow view. Frames are drawn only when something changes.
#include "pc_camera.h"
#include "pc_mesh.h"

#include <QRhiWidget>

#include <map>
#include <memory>
#include <optional>

class QRhiBuffer;
class QRhiGraphicsPipeline;
class QRhiShaderResourceBindings;
class QTimer;
class QVariantAnimation;

namespace ludoris::desktop::pc3d {

// How the flow view marks a part or a cable. Empty everywhere on "My hardware".
struct PartMark {
    QString badge;              // "Sets the pace", "4 of 7"
    bool warn = false;          // amber
    bool bad = false;           // red: a bottleneck or a weak link
    std::optional<double> load; // 0..1, drawn as a bar under the label
    QString note;               // replaces the spec line under the title
    QStringList tooltip;        // added to the tooltip
};
struct CableMark {
    double speed = 0;           // pulses a second along the cable; 0 stands still
    double intensity = 0;       // 0..1
    bool measured = true;       // false: dashed grey
    bool warn = false;
    QString label;              // replaces the cable's label
    bool reversed = false;      // most of the traffic runs against the direction the cable is drawn in
};
struct Marks {
    std::map<std::string, PartMark> parts;                              // by part id
    std::map<std::pair<std::string, std::string>, CableMark> cables;     // by (from, to)
    bool flow = false;          // cables without a mark are quiet
};

class PcView : public QRhiWidget {
    Q_OBJECT
public:
    explicit PcView(QWidget* parent = nullptr);
    ~PcView() override;

    void setScene(Scene scene);
    void setMarks(Marks marks);
    const Scene& scene() const { return scene_; }
    const Camera& camera() const { return camera_; }
    // True once Direct3D 11 has failed to start: no other drawing tries again.
    static bool unavailable();
    QString selectedPart() const;
    void selectPart(const QString& id);   // empty clears
    void focusPart(const QString& id);    // selects and eases the camera to it
    void resetCamera();
    // For screen readers: the part pointed at (or walked to with Tab), and where a part is on screen.
    int pointedPart() const { return hovered_; }
    int chosenPart() const { return selected_; }
    QRect partArea(int index) const;
    // Keeps the view the player turned to, after the drawing was made again.
    void keepView(const Camera& camera);
    // While a recording runs and Ludoris is not in front, nothing is drawn.
    void setPaused(bool paused);
    // Shows the drawing as unavailable, as a failed start does (used to look at that screen).
    void failForInspection();
    // Draws as with Windows' animations off: nothing moves, arrows say which way (used to look at that screen).
    void stillForInspection(bool still);
    bool animating() const;   // pulses are moving

signals:
    void partChosen(const QString& id);   // click or Enter; empty when the selection is cleared
    void markChosen(const QString& id);   // a click on a label that carries an amber mark
    void failed();                        // Direct3D 11 could not start; the page shows the list instead

protected:
    void initialize(QRhiCommandBuffer* cb) override;
    void render(QRhiCommandBuffer* cb) override;
    void releaseResources() override;
    void resizeEvent(QResizeEvent* event) override;
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;
    void changeEvent(QEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void leaveEvent(QEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void focusInEvent(QFocusEvent* event) override;
    void focusOutEvent(QFocusEvent* event) override;
    bool focusNextPrevChild(bool next) override;

private:
    class Overlay;
    struct Draw {
        quint32 first = 0, count = 0;
        int part = -1, cable = -1;
        Material material = Material::Part;
        int layer = 0;   // 0 shadows, 1 solids, 2 lines, 3 outlines, 4 see-through solids
        float level = -1;
    };

    void buildGeometry();
    void changed();                       // the next frame differs: draw it
    void setHovered(int part);
    void easeTo(const Camera& goal);
    int partAt(const QPointF& position) const;
    void updateAnimation();

    Scene scene_;
    Marks marks_;
    Camera camera_;
    float fitDistance_ = 1200;
    bool cameraMoved_ = false;
    bool paused_ = false;
    bool still_ = false;
    bool moves() const;   // animations are on in Windows
    bool broken_ = false;
    int hovered_ = -1;
    int selected_ = -1;
    QPointF pointer_, pressed_;
    bool dragging_ = false;
    bool moved_ = false;

    std::vector<Vertex> vertices_;
    std::vector<Draw> draws_;
    bool geometryDirty_ = true;
    bool itemsStale_ = true;              // something besides the clock changed since the last frame
    std::vector<quint32> order_;          // the draws of a frame

    QRhi* rhi_ = nullptr;
    std::unique_ptr<QRhiBuffer> vertexBuffer_, frameBuffer_, itemBuffer_;
    std::unique_ptr<QRhiShaderResourceBindings> bindings_;
    std::unique_ptr<QRhiGraphicsPipeline> solid_, blended_, lines_;
    quint32 itemStride_ = 0;

    Overlay* overlay_ = nullptr;
    QTimer* clock_ = nullptr;
    QVariantAnimation* ease_ = nullptr;
    double seconds_ = 0;
};

}  // namespace ludoris::desktop::pc3d
