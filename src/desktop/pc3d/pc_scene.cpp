#include "pc_scene.h"

#include <array>
#include <cctype>

namespace ludoris::desktop::pc3d {
namespace {

using application::PcComponent;
using application::PcKind;
using application::PcLink;
using application::PcLinkKind;
using application::PcModel;

constexpr float kBoardLeft = -122, kBoardRight = 122, kBoardBottom = -152, kBoardTop = 152;
constexpr float kDesk = -176;   // the surface everything stands on

// "and 1 more drive", "and 3 more drives".
std::string more(std::size_t count, const std::string& what) {
    return "and " + std::to_string(count) + " more " + what + (count == 1 ? "" : "s");
}

// The board's maker without the company form, so that the product name fits a label.
std::string boardNote(const std::string& line) {
    for (const char* form : {"Co., Ltd. ", "COMPUTER INC. ", "Corporation ", "Inc. "}) {
        const auto at = line.find(form);
        if (at == std::string::npos) continue;
        std::string maker = line.substr(0, line.find(' '));
        return maker + " " + line.substr(at + std::string(form).size());
    }
    return line;
}

// ---- the builder ----

struct Builder {
    const PcModel& model;
    Scene scene;

    int part(const PcComponent& c, const Vec3& anchor, const Vec3& lift) {
        Part p;
        p.id = c.id;
        p.kind = c.kind;
        p.title = shortTitle(c.title);
        if (!c.lines.empty()) p.note = c.kind == PcKind::Board ? boardNote(c.lines.front()) : c.lines.front();
        p.lines = c.lines;
        p.warning = !c.warning.empty() ? c.warning
                    : c.status == MetricStatus::Ambiguous ? c.reason
                                                          : std::string();
        p.anchor = anchor;
        p.lift = lift;
        p.used = c.usedForRecording;
        p.integrated = c.integrated;
        p.holdsGame = c.holdsGame;
        scene.parts.push_back(std::move(p));
        return static_cast<int>(scene.parts.size()) - 1;
    }

    void add(Prim prim) {
        Box box;
        if (prim.shape == Shape::Tube) {
            for (const auto& p : prim.path) box.add(Box::around(p, {prim.radius * 2, prim.radius * 2, prim.radius * 2}));
        } else if (prim.shape == Shape::Cylinder) {
            Vec3 size{prim.size.x, prim.size.x, prim.size.x};
            (prim.axis == 0 ? size.x : prim.axis == 1 ? size.y : size.z) = prim.size.y;
            box = Box::around(prim.center, size);
        } else {
            box = Box::around(prim.center, prim.size);
        }
        if (prim.shape != Shape::Shadow) {
            scene.bounds.add(box);
            if (prim.part >= 0 && prim.shape != Shape::Tube) scene.parts[static_cast<std::size_t>(prim.part)].box.add(box);
        }
        scene.prims.push_back(std::move(prim));
    }

    void box(int part, const Vec3& center, const Vec3& size, Material material) {
        Prim p;
        p.center = center;
        p.size = size;
        p.material = material;
        p.part = part;
        add(std::move(p));
    }
    void rounded(int part, const Vec3& center, const Vec3& size, float radius, Material material) {
        Prim p;
        p.shape = Shape::RoundedBox;
        p.center = center;
        p.size = size;
        p.radius = radius;
        p.material = material;
        p.part = part;
        add(std::move(p));
    }
    void disc(int part, const Vec3& center, float diameter, float height, int axis, Material material) {
        Prim p;
        p.shape = Shape::Cylinder;
        p.center = center;
        p.size = {diameter, height, 0};
        p.axis = axis;
        p.material = material;
        p.part = part;
        add(std::move(p));
    }
    // A soft dark patch on the surface under a part; `axis` is the surface's normal.
    void shadow(int part, const Vec3& center, const Vec3& size, int axis) {
        Prim p;
        p.shape = Shape::Shadow;
        p.center = center;
        p.size = size;
        p.axis = axis;
        p.material = Material::Shadow;
        p.part = part;
        add(std::move(p));
    }
    void boardShadow(int part, float x, float y, float width, float height) {
        shadow(part, {x + 3, y - 4, 0.4f}, {width + 16, height + 16, 0}, 2);
    }
    void deskShadow(int part, float x, float z, float width, float depth) {
        shadow(part, {x, kDesk + 0.4f, z}, {width + 28, 0, depth + 28}, 1);
    }

    void tube(std::vector<Vec3> path, float radius, Material material, int cable) {
        Prim p;
        p.shape = Shape::Tube;
        p.path = std::move(path);
        p.radius = radius;
        p.material = material;
        p.cable = cable;
        add(std::move(p));
    }
    void cable(const PcLink& link, std::vector<Vec3> path, float radius, Material material, const Vec3& anchor) {
        Cable c;
        c.from = link.from;
        c.to = link.to;
        c.kind = link.kind;
        c.label = link.label;
        c.path = path;
        c.anchor = anchor;
        scene.cables.push_back(std::move(c));
        tube(std::move(path), radius, material, static_cast<int>(scene.cables.size()) - 1);
    }

    const PcLink* linkOf(const std::string& id, PcLinkKind kind) const {
        for (const auto& l : model.links)
            if (l.kind == kind && (l.from == id || l.to == id)) return &l;
        return nullptr;
    }
    std::vector<const PcComponent*> all(PcKind kind) const {
        std::vector<const PcComponent*> out;
        for (const auto& c : model.components)
            if (c.kind == kind) out.push_back(&c);
        return out;
    }
};

// Where the cables of the graphics adapters start: the bracket of a card, or the board's own sockets.
struct Outputs {
    std::string id;
    Vec3 at;
    int used = 0;
};

// One small tile per logical processor, laid over the heat spreader.
void coreTiles(Builder& b, int part, const Vec3& centre, float width, const std::vector<double>& busy, bool flat) {
    if (busy.empty()) return;
    const int count = std::min<int>(static_cast<int>(busy.size()), 128);
    int columns = 1;
    while (columns * columns < count) ++columns;
    const int rows = (count + columns - 1) / columns;
    const float step = width / static_cast<float>(columns);
    for (int i = 0; i < count; ++i) {
        const float x = -width / 2 + step * (static_cast<float>(i % columns) + 0.5f);
        const float y = (static_cast<float>(rows) / 2 - static_cast<float>(i / columns) - 0.5f) * step;
        const Vec3 at = flat ? centre + Vec3{x, 0, -y} : centre + Vec3{x, y, 0};
        const Vec3 size = flat ? Vec3{step * 0.76f, 1.2f, step * 0.76f} : Vec3{step * 0.76f, step * 0.76f, 1.2f};
        b.box(part, at, size, Material::Dark);
        b.scene.prims.back().level = static_cast<float>(std::clamp(busy[static_cast<std::size_t>(i)] / 100.0, 0.0, 1.0));
    }
}

// ---- a PC with a standing mainboard ----

struct DesktopLayout {
    Builder& b;
    const SceneOptions& options;
    std::vector<Outputs> outputs;
    static constexpr float kCpuX = -30, kCpuY = 84;

    void board() {
        const PcComponent* c = b.model.find("board");
        const int part = c ? b.part(*c, {-80, kBoardTop + 4, 2}, {0, 0, 1}) : -1;
        b.box(part, {0, 0, -1}, {kBoardRight - kBoardLeft, kBoardTop - kBoardBottom, 2}, Material::Board);
        // Two feet, so the board does not float.
        for (const float x : {-92.0f, 92.0f})
            b.box(-1, {x, (kBoardBottom + kDesk) / 2, -8}, {26, kBoardBottom - kDesk, 30}, Material::Dark);
        b.deskShadow(-1, 0, -8, kBoardRight - kBoardLeft, 36);
        // The sockets at the back edge.
        b.box(part, {-113, 96, 13}, {18, 78, 26}, Material::Part);
        for (int i = 0; i < 5; ++i) b.box(part, {-122.5f, 66.0f + i * 15.0f, 14}, {1.5f, 9, 16}, Material::Dark);
    }

    void processor() {
        const PcComponent* c = b.model.find("cpu");
        if (!c) return;
        const int part = b.part(*c, {kCpuX, kCpuY + 36, 14}, {0, 0, 1});
        b.boardShadow(part, kCpuX, kCpuY, 62, 62);
        b.box(part, {kCpuX, kCpuY, 1.5f}, {62, 62, 3}, Material::Dark);
        b.rounded(part, {kCpuX, kCpuY, 6.5f}, {46, 46, 7}, 2.5f, Material::Metal);
        coreTiles(b, part, {kCpuX, kCpuY, 10.4f}, 40, options.coreBusy, false);
    }

    void power() {
        const PcComponent* c = b.model.find("psu");
        if (!c) return;
        const Vec3 at{214, kDesk + 44, -96};
        const int part = b.part(*c, {at.x, at.y + 50, at.z + 40}, {0, 1, 0});
        b.scene.parts[static_cast<std::size_t>(part)].note = "not detectable";
        b.deskShadow(part, at.x, at.z, 140, 80);
        b.rounded(part, at, {140, 86, 80}, 5, Material::Ghost);
        for (const auto& link : b.model.links) {
            if (link.kind != PcLinkKind::Power) continue;
            const bool board = link.to == "board";
            const int to = board ? -1 : b.scene.partIndex(link.to);
            if (!board && to < 0) continue;
            const Vec3 end = board ? Vec3{kBoardRight - 4, 110, 4}
                                   : Vec3{b.scene.parts[static_cast<std::size_t>(to)].box.max.x - 24,
                                          b.scene.parts[static_cast<std::size_t>(to)].box.min.y, 92};
            const float side = board ? 0.0f : 14.0f;
            b.cable(link, {{at.x - 70, at.y - 10 + side, at.z + 30}, {150 + side, at.y - 10, at.z + 30}, {150 + side, end.y, end.z}, end},
                    3.4f, Material::Ghost, {152 + side, (at.y + end.y) / 2, (at.z + end.z) / 2});
        }
    }

    void memory() {
        const auto slots = b.all(PcKind::MemorySlot);
        const int count = std::min<int>(static_cast<int>(slots.size()), kMaxMemorySlots);
        const float step = count > 4 ? 11.0f : 14.0f;
        for (int i = 0; i < count; ++i) {
            const PcComponent& c = *slots[static_cast<std::size_t>(i)];
            const float x = 34.0f + static_cast<float>(i) * step;
            const int part = b.part(c, {x, 148, 36}, {0, 0, 1});
            b.boardShadow(part, x, 74, 7, 136);
            b.box(part, {x, 74, 2.5f}, {8, 140, 5}, Material::Dark);
            if (c.empty) continue;
            b.box(part, {x, 74, 19}, {4.5f, 133, 28}, Material::PartLight);
            b.box(part, {x, 74, 34.5f}, {5.5f, 129, 3}, Material::Metal);
        }
    }

    void graphics() {
        std::vector<const PcComponent*> cards;
        const PcComponent* integrated = nullptr;
        for (const auto* g : b.all(PcKind::Graphics)) {
            if (g->integrated) integrated = g;
            else cards.push_back(g);
        }
        // The card recordings are made on sits in the first slot.
        std::stable_sort(cards.begin(), cards.end(),
                         [](const PcComponent* a, const PcComponent* z) { return a->usedForRecording > z->usedForRecording; });
        const bool two = cards.size() > 1;
        for (std::size_t i = 0; i < cards.size() && i < 2; ++i) card(*cards[i], i == 0 ? (two ? -60.0f : -84.0f) : -112.0f, two);
        if (cards.size() > 2)
            b.scene.notes.push_back({more(cards.size() - 2, "graphics card"), {-60, -146, 20}});
        if (integrated) {
            const int part = b.part(*integrated, {kCpuX + 40, kCpuY + 14, 14}, {0, 0, 1});
            b.box(part, {kCpuX + 11, kCpuY + 11, 10.6f}, {17, 17, 1.2f}, Material::Dark);
            outputs.push_back({integrated->id, {-124, 100, 16}});
        }
    }

    void card(const PcComponent& c, float y, bool two) {
        const float thick = two ? 34.0f : 44.0f;
        const float left = -118, right = 138, depth = 108;
        const float cx = (left + right) / 2, width = right - left;
        const int part = b.part(c, {cx + 40, y + thick / 2 + 4, depth}, {0, 0, 1});
        b.boardShadow(part, cx, y, width, thick);
        b.box(part, {cx, y, 3}, {width - 60, 6, 5}, Material::Dark);   // the slot
        b.rounded(part, {cx, y, 6 + depth / 2}, {width, thick, depth}, 6, Material::Part);
        b.box(part, {left - 3, y, 62}, {3, thick + 8, 124}, Material::Metal);   // the bracket
        // A lime edge marks the card recordings are made on.
        b.box(part, {cx, y - thick / 2 + 7, depth + 6.6f}, {width - 30, 3, 1}, c.usedForRecording ? Material::Accent : Material::PartLight);
        b.box(part, {cx - 20, y + 2, depth + 6.4f}, {width - 90, thick / 3.2f, 0.8f}, Material::Dark);
        const int fans = c.fans.value_or(0);
        if (fans > 0) {
            const int drawn = std::min(fans, 3);
            const float diameter = std::min(76.0f, (width - 20) / static_cast<float>(drawn) - 8);
            const float step = width / static_cast<float>(drawn);
            for (int i = 0; i < drawn; ++i) {
                const float fx = left + step * (static_cast<float>(i) + 0.5f);
                const Vec3 top{fx, y + thick / 2, 6 + depth / 2};
                b.disc(part, top + Vec3{0, 0.5f, 0}, diameter, 1.2f, 1, Material::Dark);
                b.disc(part, top + Vec3{0, 1.4f, 0}, diameter * 0.30f, 1.4f, 1, Material::PartLight);
                for (int blade = 0; blade < 7; ++blade) {
                    const float a = static_cast<float>(blade) * 0.8976f;
                    b.tube({top + Vec3{std::cos(a) * diameter * 0.16f, 1.4f, std::sin(a) * diameter * 0.16f},
                            top + Vec3{std::cos(a + 0.5f) * diameter * 0.44f, 1.4f, std::sin(a + 0.5f) * diameter * 0.44f}},
                           1.3f, Material::PartLight, -1);
                    b.scene.prims.back().part = part;
                }
            }
        } else {
            b.box(part, {cx, y + thick / 2 + 0.8f, 6 + depth / 2}, {width - 40, 1.6f, 10}, Material::PartLight);
        }
        outputs.push_back({c.id, {left - 6, y, 40}});
        if (const PcLink* link = b.linkOf(c.id, PcLinkKind::Pcie)) {
            const float slotX = kCpuX + (y < -100 ? 24.0f : 16.0f);
            b.cable(*link, {{slotX, y + thick / 2, 1.8f}, {slotX, kCpuY - 31, 1.8f}}, 2.6f, Material::Trace,
                    {slotX + 10, (y + thick / 2 + kCpuY - 31) / 2, 4});
        }
    }

    void memoryTraces() {
        float y = kCpuY + 18;
        for (const auto* c : b.all(PcKind::MemorySlot)) {
            const int index = b.scene.partIndex(c->id);
            if (index < 0 || c->empty) continue;
            if (const PcLink* link = b.linkOf(c->id, PcLinkKind::Memory)) {
                const float x = b.scene.parts[static_cast<std::size_t>(index)].anchor.x;
                b.cable(*link, {{kCpuX + 31, y, 1.6f}, {x, y, 1.6f}}, 1.6f, Material::Trace, {x, y, 3});
                y -= 9;
            }
        }
    }

    void drives() {
        const auto drives = b.all(PcKind::Drive);
        const std::array<Vec3, 4> stick{{{-66, -8, 0}, {-66, 18, 0}, {36, -8, 0}, {-66, 42, 0}}};
        std::size_t sticks = 0, boxes = 0;
        const int shown = std::min<int>(static_cast<int>(drives.size()), kMaxDrives);
        for (int i = 0; i < shown; ++i) {
            const PcComponent& c = *drives[static_cast<std::size_t>(i)];
            const PcLink* link = b.linkOf(c.id, PcLinkKind::Pcie);
            if (link && sticks < stick.size()) {
                const Vec3 at = stick[sticks++];
                const int part = b.part(c, {at.x, at.y + 13, 8}, {0, 0, 1});
                b.boardShadow(part, at.x, at.y, 80, 16);
                b.box(part, {at.x, at.y, 2.5f}, {80, 17, 4}, Material::PartLight);
                for (int chip = 0; chip < 3; ++chip)
                    b.box(part, {at.x - 22 + chip * 22.0f, at.y, 5.2f}, {16, 13, 1.6f}, Material::Dark);
                b.box(part, {at.x + 36, at.y, 4.8f}, {4, 11, 0.8f}, c.holdsGame ? Material::Accent : Material::Metal);
                // A trace to the processor: up the left edge of the board, or for the right-hand socket up beside the chip.
                const float step = static_cast<float>(sticks);
                const float lane = -109 - step * 3;
                const std::vector<Vec3> path =
                    at.x > 0 ? std::vector<Vec3>{{at.x - 40, at.y, 1.5f}, {kCpuX + 27, at.y, 1.5f}, {kCpuX + 27, kCpuY - 31, 1.5f}}
                             : std::vector<Vec3>{{at.x - 40, at.y, 1.5f}, {lane, at.y, 1.5f}, {lane, kCpuY - 10 - step * 4, 1.5f},
                                                 {kCpuX - 31, kCpuY - 10 - step * 4, 1.5f}};
                b.cable(*link, path, 1.4f, Material::Trace, {path[1].x, at.y + 8, 3});
            } else {
                const float y = kDesk + 9 + static_cast<float>(boxes++) * 19;
                const float x = 190, z = 26;
                const int part = b.part(c, {x, y + 12, z + 40}, {0, 1, 0});
                if (boxes == 1) b.deskShadow(part, x, z, 72, 96);
                b.rounded(part, {x, y, z}, {72, 17, 96}, 3, Material::PartLight);
                b.box(part, {x, y, z + 48.4f}, {44, 4, 1}, c.holdsGame ? Material::Accent : Material::Metal);
                const PcLink* other = link ? link : b.linkOf(c.id, PcLinkKind::Sata);
                if (!other) other = b.linkOf(c.id, PcLinkKind::Usb);
                if (other)
                    b.cable(*other, {{x - 36, y, z}, {140, y, z}, {132, -130, 8}, {kBoardRight - 2, -130, 4}}, 2.4f,
                            Material::Cable, {142, y, z});
            }
        }
        if (static_cast<int>(drives.size()) > shown)
            b.scene.notes.push_back({more(drives.size() - static_cast<std::size_t>(shown), "drive"),
                                     {190, kDesk + 14 + static_cast<float>(boxes) * 19, 26}});
    }

    void displays() {
        const auto displays = b.all(PcKind::Display);
        const bool wide = b.all(PcKind::Drive).size() > 0;
        const std::array<Vec3, 4> at{{{-292, 0, 46}, {wide ? 340.0f : 270.0f, 0, 30}, {-292, 138, 30}, {wide ? 340.0f : 270.0f, 138, 14}}};
        const int shown = std::min<int>(static_cast<int>(displays.size()), kMaxDisplays);
        for (int i = 0; i < shown; ++i) {
            const PcComponent& c = *displays[static_cast<std::size_t>(i)];
            const Vec3 p = at[static_cast<std::size_t>(i)];
            const float w = 190, h = 112;
            const float bottom = kDesk + 40 + p.y;
            const Vec3 screen{p.x, bottom + h / 2, p.z};
            const int part = b.part(c, {p.x, bottom + h + 6, p.z + 6}, {0, 1, 0});
            b.deskShadow(part, p.x, p.z - 8, 96, 56);
            b.rounded(part, screen, {w, h, 9}, 3, Material::Part);
            b.box(part, screen + Vec3{0, 3, 5}, {w - 12, h - 18, 1}, Material::Screen);
            // Stands belong to no part, so only the screen is picked and lifted.
            b.box(-1, {p.x, (kDesk + bottom) / 2 + 2, p.z - 9}, {12, bottom - kDesk, 8}, Material::Dark);
            b.box(-1, {p.x, kDesk + 3, p.z - 8}, {82, 6, 50}, Material::Dark);
            cableTo(c, {p.x, bottom + 6, p.z - 5});
        }
        if (static_cast<int>(displays.size()) > shown)
            b.scene.notes.push_back({more(displays.size() - static_cast<std::size_t>(shown), "screen"), {-292, 190, 30}});
    }

    void cableTo(const PcComponent& display, const Vec3& end) {
        const PcLink* link = b.linkOf(display.id, PcLinkKind::Display);
        if (!link) return;
        for (auto& o : outputs) {
            if (o.id != link->from) continue;
            const float spread = static_cast<float>(o.used++) * 9;
            const Vec3 start = o.at + Vec3{0, 0, spread};
            const float x = -150 - spread;
            const float floor = kDesk + 4;
            std::vector<Vec3> path{start, {x, start.y, start.z}, {x, floor, start.z}};
            if (end.x > 0) {   // round behind the board to the screens on the right
                path.push_back({x, floor, -56 - spread});
                path.push_back({end.x, floor, -56 - spread});
            }
            path.push_back({end.x, floor, end.z - 12});
            path.push_back({end.x, end.y, end.z - 12});
            path.push_back(end);
            b.cable(*link, path, 2.8f, Material::Cable, {end.x, floor + 8, end.z + 10});
            return;
        }
    }

    void run() {
        board();
        processor();
        memory();
        graphics();
        memoryTraces();
        drives();
        displays();
        if (options.power) power();
    }
};

// ---- a laptop: the same parts lying flat in an open chassis, with its own screen standing behind ----

struct LaptopLayout {
    Builder& b;
    const SceneOptions& options;
    std::vector<Outputs> outputs;
    static constexpr float kFloor = kDesk + 16;   // the top of the board
    static constexpr float kCpuX = -52, kCpuZ = -16;

    void run() {
        const PcComponent* board = b.model.find("board");
        const int boardPart = board ? b.part(*board, {-150, kFloor + 4, 96}, {0, 1, 0}) : -1;
        b.deskShadow(-1, 0, 0, 340, 236);
        b.rounded(-1, {0, kDesk + 5, 0}, {344, 10, 240}, 5, Material::Dark);
        b.box(boardPart, {0, kFloor - 3, -8}, {322, 4, 208}, Material::Board);

        if (const PcComponent* c = b.model.find("cpu")) {
            const int part = b.part(*c, {kCpuX, kFloor + 14, kCpuZ - 20}, {0, 1, 0});
            b.box(part, {kCpuX, kFloor, kCpuZ}, {50, 3, 50}, Material::Dark);
            b.rounded(part, {kCpuX, kFloor + 4, kCpuZ}, {36, 5, 36}, 2, Material::Metal);
            coreTiles(b, part, {kCpuX, kFloor + 6.8f, kCpuZ}, 30, options.coreBusy, true);
        }
        int cards = 0;
        for (const auto* g : b.all(PcKind::Graphics)) {
            if (g->integrated) {
                const int part = b.part(*g, {kCpuX + 40, kFloor + 14, kCpuZ + 10}, {0, 1, 0});
                b.box(part, {kCpuX + 8, kFloor + 7, kCpuZ + 8}, {13, 1.2f, 13}, Material::Dark);
                outputs.push_back({g->id, {-172, kFloor, 30}});
                continue;
            }
            const float x = 40 + static_cast<float>(cards++) * 62;
            const int part = b.part(*g, {x, kFloor + 16, kCpuZ - 16}, {0, 1, 0});
            b.box(part, {x, kFloor, kCpuZ}, {56, 3, 56}, Material::PartLight);
            b.rounded(part, {x, kFloor + 4, kCpuZ}, {30, 5, 30}, 2, Material::Metal);
            b.box(part, {x, kFloor + 2, kCpuZ + 24}, {40, 1, 3}, g->usedForRecording ? Material::Accent : Material::Part);
            outputs.push_back({g->id, {-172, kFloor, 30 + static_cast<float>(cards) * 12}});
            if (const PcLink* link = b.linkOf(g->id, PcLinkKind::Pcie))
                b.cable(*link, {{kCpuX + 25, kFloor, kCpuZ - 14}, {x - 28, kFloor, kCpuZ - 14}}, 2.2f, Material::Trace,
                        {(kCpuX + x) / 2, kFloor + 4, kCpuZ - 24});
        }
        float x = -130;
        int slot = 0;
        for (const auto* c : b.all(PcKind::MemorySlot)) {
            if (slot >= 4) break;
            const float mx = x + static_cast<float>(slot % 2) * 72;
            const float z = -86 + static_cast<float>(slot / 2) * 26;
            ++slot;
            const int part = b.part(*c, {mx, kFloor + 12, z - 6}, {0, 1, 0});
            b.box(part, {mx, kFloor, z}, {66, 2, 20}, Material::Dark);
            if (c->empty) continue;
            b.box(part, {mx, kFloor + 3, z}, {62, 3, 18}, Material::PartLight);
            if (const PcLink* link = b.linkOf(c->id, PcLinkKind::Memory))
                b.cable(*link, {{kCpuX - 10, kFloor, kCpuZ - 25}, {mx, kFloor, z + 10}}, 1.4f, Material::Trace, {mx, kFloor + 3, z + 14});
        }
        drives();
        displays(boardPart);
    }

    void drives() {
        const auto drives = b.all(PcKind::Drive);
        const int shown = std::min<int>(static_cast<int>(drives.size()), kMaxDrives);
        int boxes = 0, sticks = 0;
        for (int i = 0; i < shown; ++i) {
            const PcComponent& c = *drives[static_cast<std::size_t>(i)];
            const PcLink* link = b.linkOf(c.id, PcLinkKind::Pcie);
            if (link && sticks < 2) {
                const float z = 48 + static_cast<float>(sticks++) * 26;
                const float x = -96;
                const int part = b.part(c, {x, kFloor + 12, z}, {0, 1, 0});
                b.box(part, {x, kFloor, z}, {78, 4, 18}, Material::PartLight);
                b.box(part, {x + 34, kFloor + 2.4f, z}, {4, 0.8f, 12}, c.holdsGame ? Material::Accent : Material::Metal);
                b.cable(*link, {{x + 40, kFloor, z}, {kCpuX, kFloor, z}, {kCpuX, kFloor, kCpuZ + 25}}, 1.4f, Material::Trace,
                        {x + 50, kFloor + 3, z + 8});
            } else {
                const float y = kDesk + 9 + static_cast<float>(boxes++) * 19;
                const int part = b.part(c, {236, y + 14, 70}, {0, 1, 0});
                b.rounded(part, {236, y, 40}, {70, 17, 92}, 3, Material::PartLight);
                b.box(part, {236, y, 86.4f}, {42, 4, 1}, c.holdsGame ? Material::Accent : Material::Metal);
                const PcLink* other = link ? link : b.linkOf(c.id, PcLinkKind::Usb);
                if (!other) other = b.linkOf(c.id, PcLinkKind::Sata);
                if (other) b.cable(*other, {{201, y, 40}, {182, y, 40}, {182, kFloor, 40}, {170, kFloor, 40}}, 2.4f, Material::Cable,
                                   {184, y, 46});
            }
        }
        if (static_cast<int>(drives.size()) > shown)
            b.scene.notes.push_back({more(drives.size() - static_cast<std::size_t>(shown), "drive"),
                                     {236, kDesk + 14 + static_cast<float>(boxes) * 19, 40}});
    }

    void displays(int boardPart) {
        const auto displays = b.all(PcKind::Display);
        // The built-in screen is the lid.
        const PcComponent* own = nullptr;
        std::vector<const PcComponent*> external;
        for (const auto* c : displays) {
            const PcLink* link = b.linkOf(c->id, PcLinkKind::Display);
            if (!own && link && link->label == "internal") own = c;
            else external.push_back(c);
        }
        const Vec3 lid{0, kDesk + 126, -124};
        const int part = own ? b.part(*own, {90, kDesk + 244, -118}, {0, 1, 0}) : boardPart >= 0 ? -1 : -1;
        b.rounded(part, lid, {344, 226, 8}, 4, Material::Part);
        b.box(part, lid + Vec3{0, 2, 4.6f}, {326, 204, 1}, own ? Material::Screen : Material::Dark);

        const int shown = std::min<int>(static_cast<int>(external.size()), kMaxDisplays - 1);
        for (int i = 0; i < shown; ++i) {
            const PcComponent& c = *external[static_cast<std::size_t>(i)];
            const float px = i == 0 ? -300.0f : 340.0f + static_cast<float>(i - 1) * 210;
            const float bottom = kDesk + 40;
            const Vec3 screen{px, bottom + 56, -40};
            const int monitor = b.part(c, {px, bottom + 118, -34}, {0, 1, 0});
            b.deskShadow(monitor, px, -48, 96, 56);
            b.rounded(monitor, screen, {190, 112, 9}, 3, Material::Part);
            b.box(monitor, screen + Vec3{0, 3, 5}, {178, 94, 1}, Material::Screen);
            b.box(-1, {px, (kDesk + bottom) / 2 + 2, -49}, {12, bottom - kDesk, 8}, Material::Dark);
            b.box(-1, {px, kDesk + 3, -48}, {82, 6, 50}, Material::Dark);
            const PcLink* link = b.linkOf(c.id, PcLinkKind::Display);
            if (!link) continue;
            for (auto& o : outputs) {
                if (o.id != link->from) continue;
                const float side = px < 0 ? -188.0f : 188.0f;
                const float z = 30 + static_cast<float>(o.used++) * 9;
                b.cable(*link, {{side < 0 ? -172.0f : 172.0f, kFloor - 6, z}, {side, kDesk + 4, z}, {px, kDesk + 4, z},
                                {px, kDesk + 4, -54}, {px, bottom + 6, -46}},
                        2.8f, Material::Cable, {px, kDesk + 14, z + 6});
                break;
            }
        }
        if (static_cast<int>(external.size()) > shown)
            b.scene.notes.push_back({more(external.size() - static_cast<std::size_t>(shown), "screen"),
                                     {-300, kDesk + 190, -40}});
    }
};

std::string trimmed(std::string s) {
    while (!s.empty() && s.back() == ' ') s.pop_back();
    while (!s.empty() && s.front() == ' ') s.erase(s.begin());
    return s;
}

}  // namespace

std::string shortTitle(const std::string& title) {
    std::string out = title;
    for (const char* maker : {"NVIDIA ", "AMD ", "Intel(R) ", "Intel "})
        if (out.starts_with(maker) && out.size() > std::string(maker).size() + 4) {
            out = out.substr(std::string(maker).size());
            break;
        }
    // "Ryzen 9 9950X 16-Core Processor" -> "Ryzen 9 9950X"; "... CPU @ 3.60GHz" -> "..."
    if (const auto core = out.find("-Core Processor"); core != std::string::npos) {
        std::size_t from = core;
        while (from > 0 && std::isdigit(static_cast<unsigned char>(out[from - 1]))) --from;
        out = out.substr(0, from);
    }
    if (const auto at = out.find(" CPU @"); at != std::string::npos) out = out.substr(0, at);
    out = trimmed(out);
    if (out.size() > 30) out = trimmed(out.substr(0, 28)) + "\xE2\x80\xA6";
    return out;
}

int Scene::partIndex(const std::string& id) const {
    for (std::size_t i = 0; i < parts.size(); ++i)
        if (parts[i].id == id) return static_cast<int>(i);
    return -1;
}

Scene buildScene(const application::PcModel& model, const SceneOptions& options) {
    Builder b{model, {}};
    b.scene.laptop = model.formFactor == "laptop";
    if (model.components.empty()) return std::move(b.scene);
    if (b.scene.laptop) LaptopLayout{b, options, {}}.run();
    else DesktopLayout{b, options, {}}.run();
    return std::move(b.scene);
}

}  // namespace ludoris::desktop::pc3d
