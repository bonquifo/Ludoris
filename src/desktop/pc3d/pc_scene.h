#pragma once
// Turns the parts of one PC into what the drawing shows: simple solids, cables, labels and boxes for picking. No GPU
// and no Qt, so the layout can be tested. The same model always gives the same scene.
#include "application/pc_model.h"
#include "pc_math.h"

#include <string>
#include <vector>

namespace ludoris::desktop::pc3d {

enum class Shape { Box, RoundedBox, Cylinder, Tube, Shadow };

// What a surface is made of; the view gives each a colour.
enum class Material { Board, Part, PartLight, Metal, Dark, Screen, Trace, Cable, Accent, Warning, Estimate, Ghost, Shadow };

struct Prim {
    Shape shape = Shape::Box;
    Vec3 center;
    Vec3 size;                 // Box, RoundedBox, Shadow; Cylinder: x is the diameter, y the length along `axis`
    float radius = 0;          // RoundedBox corners, Tube thickness
    int axis = 1;              // Cylinder and Shadow: 0 x, 1 y, 2 z
    std::vector<Vec3> path;    // Tube
    Material material = Material::Part;
    int part = -1;             // index into Scene::parts; -1 belongs to no part
    int cable = -1;            // index into Scene::cables
    float level = -1;          // 0..1 for a tile that shows how busy something was
};

struct Part {
    std::string id;                     // the PcModel component's id
    application::PcKind kind = application::PcKind::Board;
    std::string title;                  // short enough for a label
    std::string note;                   // one spec line under it
    std::vector<std::string> lines;     // every known fact, for the tooltip and the panel
    std::string warning;                // shown in amber
    Box box;                            // for picking and the outline
    Vec3 anchor;                        // where the label points
    Vec3 lift{0, 0, 1};                 // the direction a hovered part moves
    bool used = false;                  // the graphics card recordings are made on
    bool integrated = false;            // graphics built into the processor
    bool holdsGame = false;
};

struct Cable {
    std::string from;
    std::string to;
    application::PcLinkKind kind = application::PcLinkKind::Pcie;
    std::string label;
    std::vector<Vec3> path;
    Vec3 anchor;
};

struct Note {
    std::string text;
    Vec3 anchor;
};

struct Scene {
    bool laptop = false;
    std::vector<Part> parts;    // in the order Tab steps through them
    std::vector<Prim> prims;
    std::vector<Cable> cables;
    std::vector<Note> notes;    // "and 2 more drives"
    Box bounds;

    int partIndex(const std::string& id) const;
};

constexpr int kMaxDrives = 4;
constexpr int kMaxDisplays = 4;
constexpr int kMaxMemorySlots = 8;

// What the flow view adds to the drawing.
struct SceneOptions {
    std::vector<double> coreBusy;   // 0..100, one tile per logical processor on the processor
    bool power = false;             // the power supply (not detectable, drawn as an outline) and its cables
};

Scene buildScene(const application::PcModel& model, const SceneOptions& options = {});

// A label-sized version of a part's name: maker words and "16-Core Processor" endings are left out.
std::string shortTitle(const std::string& title);

}  // namespace ludoris::desktop::pc3d
