#include "desktop/pc3d/pc_camera.h"
#include "desktop/pc3d/pc_mesh.h"
#include "desktop/pc3d/pc_scene.h"

#include <gtest/gtest.h>

#include <cmath>
#include <set>

using namespace ludoris;
using namespace ludoris::desktop::pc3d;
using application::PcComponent;
using application::PcKind;
using application::PcLinkKind;
using application::PcModel;

namespace {

PcComponent part(const std::string& id, PcKind kind, const std::string& title) {
    PcComponent c;
    c.id = id;
    c.kind = kind;
    c.title = title;
    c.lines = {title + " details"};
    return c;
}

struct Spec {
    int slots = 4, populated = 2, cards = 1, drives = 2, displays = 2;
    bool integrated = true, laptop = false;
};

PcModel machine(const Spec& s = {}) {
    PcModel m;
    m.formFactor = s.laptop ? "laptop" : "desktop";
    m.components.push_back(part("board", PcKind::Board, "Mainboard"));
    m.components.push_back(part("cpu", PcKind::Processor, "AMD Ryzen 9 9950X 16-Core Processor"));
    for (int i = 0; i < s.slots; ++i) {
        auto c = part("mem" + std::to_string(i), PcKind::MemorySlot, "32 GB DDR5 memory");
        c.empty = i >= s.populated;
        if (!c.empty) m.links.push_back({c.id, "cpu", PcLinkKind::Memory, "DDR5 6000 MT/s"});
        m.components.push_back(std::move(c));
    }
    int gpu = 0;
    for (int i = 0; i < s.cards; ++i) {
        auto c = part("gpu" + std::to_string(gpu++), PcKind::Graphics, "NVIDIA GeForce RTX 5090");
        c.usedForRecording = i == 0;
        c.fans = 3;
        m.links.push_back({c.id, "cpu", PcLinkKind::Pcie, "PCIe 5.0 x16"});
        m.components.push_back(std::move(c));
    }
    if (s.integrated) {
        auto c = part("gpu" + std::to_string(gpu++), PcKind::Graphics, "AMD Radeon Graphics");
        c.integrated = true;
        m.components.push_back(std::move(c));
    }
    for (int i = 0; i < s.drives; ++i) {
        const std::string id = "drive" + std::to_string(i);
        m.components.push_back(part(id, PcKind::Drive, "Example drive"));
        const bool nvme = i < 3;
        m.links.push_back({id, nvme ? "cpu" : "board", nvme ? PcLinkKind::Pcie : PcLinkKind::Sata, nvme ? "PCIe 4.0 x4" : "SATA"});
    }
    for (int i = 0; i < s.displays; ++i) {
        const std::string id = "display" + std::to_string(i);
        m.components.push_back(part(id, PcKind::Display, "Example screen"));
        const bool own = s.laptop && i == 0;
        m.links.push_back({i == 1 && s.integrated ? "gpu" + std::to_string(gpu - 1) : "gpu0", id, PcLinkKind::Display,
                           own ? "internal" : "DisplayPort"});
    }
    if (!s.laptop) m.components.push_back(part("psu", PcKind::PowerSupply, "Power supply"));
    return m;
}

bool overlaps(const Box& a, const Box& b) {
    const float gap = 0.5f;
    return a.min.x < b.max.x - gap && b.min.x < a.max.x - gap && a.min.y < b.max.y - gap && b.min.y < a.max.y - gap &&
           a.min.z < b.max.z - gap && b.min.z < a.max.z - gap;
}

void expectClean(const PcModel& model) {
    const Scene scene = buildScene(model);
    for (const auto& c : model.components) {
        if (c.kind == PcKind::PowerSupply) continue;   // not detectable, so not drawn on My hardware
        const int index = scene.partIndex(c.id);
        ASSERT_GE(index, 0) << c.id;
        EXPECT_TRUE(scene.parts[static_cast<std::size_t>(index)].box.valid()) << c.id;
    }
    const auto onTheBoard = [&](const Part& p) {
        if (p.kind == PcKind::Board) return true;
        const auto* c = model.find(p.id);
        return c && c->integrated;   // drawn on top of the processor
    };
    for (std::size_t i = 0; i < scene.parts.size(); ++i)
        for (std::size_t j = i + 1; j < scene.parts.size(); ++j) {
            const Part& a = scene.parts[i];
            const Part& b = scene.parts[j];
            if (onTheBoard(a) || onTheBoard(b)) continue;
            EXPECT_FALSE(overlaps(a.box, b.box)) << a.id << " and " << b.id;
        }
}

}  // namespace

TEST(PcScene, PlacesEveryPartOfADesktopWithoutOverlaps) {
    expectClean(machine());
    expectClean(machine({.slots = 8, .populated = 8, .cards = 2, .drives = 4, .displays = 4}));
    expectClean(machine({.slots = 2, .populated = 1, .cards = 0, .drives = 1, .displays = 1}));
}

TEST(PcScene, PlacesEveryPartOfALaptop) {
    expectClean(machine({.slots = 2, .populated = 2, .cards = 1, .drives = 1, .displays = 2, .laptop = true}));
    const Scene scene = buildScene(machine({.slots = 2, .populated = 2, .displays = 1, .laptop = true}));
    EXPECT_TRUE(scene.laptop);
}

TEST(PcScene, TheSameModelGivesTheSameDrawing) {
    const Scene a = buildScene(machine({.drives = 4, .displays = 3}));
    const Scene b = buildScene(machine({.drives = 4, .displays = 3}));
    ASSERT_EQ(a.prims.size(), b.prims.size());
    for (std::size_t i = 0; i < a.prims.size(); ++i) {
        EXPECT_EQ(a.prims[i].center, b.prims[i].center) << i;
        EXPECT_EQ(a.prims[i].path, b.prims[i].path) << i;
    }
}

TEST(PcScene, DrawsFourDrivesAndFourScreensAndCountsTheRest) {
    const Scene scene = buildScene(machine({.drives = 6, .displays = 5}));
    int drives = 0, displays = 0;
    for (const auto& p : scene.parts) {
        drives += p.kind == PcKind::Drive;
        displays += p.kind == PcKind::Display;
    }
    EXPECT_EQ(drives, kMaxDrives);
    EXPECT_EQ(displays, kMaxDisplays);
    ASSERT_EQ(scene.notes.size(), 2u);
    EXPECT_EQ(scene.notes[0].text, "and 2 more drives");
    EXPECT_EQ(scene.notes[1].text, "and 1 more screen");
}

TEST(PcScene, CablesRunFromTheAdapterThatDrivesEachScreen) {
    const Scene scene = buildScene(machine({.displays = 2}));
    std::set<std::string> from;
    for (const auto& c : scene.cables)
        if (c.kind == PcLinkKind::Display) from.insert(c.from);
    EXPECT_EQ(from, (std::set<std::string>{"gpu0", "gpu1"}));
}

TEST(PcScene, AnEmptyModelGivesAnEmptyDrawing) {
    const Scene scene = buildScene(PcModel{});
    EXPECT_TRUE(scene.parts.empty());
    EXPECT_TRUE(scene.prims.empty());
}

TEST(PcScene, ShortensNamesForLabels) {
    EXPECT_EQ(shortTitle("AMD Ryzen 9 9950X 16-Core Processor"), "Ryzen 9 9950X");
    EXPECT_EQ(shortTitle("NVIDIA GeForce RTX 5090"), "GeForce RTX 5090");
    EXPECT_EQ(shortTitle("Intel(R) Core(TM) i9-9900K CPU @ 3.60GHz"), "Core(TM) i9-9900K");
    EXPECT_LE(shortTitle("A very long maker and model name that never ends at all").size(), 34u);
}

TEST(PcCamera, TheFittedViewShowsEveryCorner) {
    const Scene scene = buildScene(machine({.drives = 3, .displays = 2}));
    for (const float aspect : {2.0f, 1.3f, 0.8f}) {
        const Camera camera = fitCamera(scene.bounds, aspect);
        const float width = 900 * aspect, height = 900;
        for (int i = 0; i < 8; ++i) {
            const Vec3 corner{i & 1 ? scene.bounds.max.x : scene.bounds.min.x, i & 2 ? scene.bounds.max.y : scene.bounds.min.y,
                              i & 4 ? scene.bounds.max.z : scene.bounds.min.z};
            float x = 0, y = 0;
            ASSERT_TRUE(camera.project(corner, width, height, x, y));
            EXPECT_GE(x, -1);
            EXPECT_LE(x, width + 1);
            EXPECT_GE(y, -1);
            EXPECT_LE(y, height + 1);
        }
    }
}

TEST(PcCamera, ARayThroughAPartPicksItFromThreeAngles) {
    const Scene scene = buildScene(machine());
    constexpr float width = 1200, height = 700;
    for (const float yaw : {-40.0f, 0.0f, 35.0f}) {
        Camera camera = fitCamera(scene.bounds, width / height);
        camera.yaw = yaw;
        for (const char* id : {"cpu", "gpu0", "mem0", "display0", "drive0"}) {
            const Part& p = scene.parts[static_cast<std::size_t>(scene.partIndex(id))];
            // The middle of the face turned to the viewer.
            const Vec3 front{p.box.center().x, p.box.center().y, p.box.max.z};
            float x = 0, y = 0;
            ASSERT_TRUE(camera.project(front, width, height, x, y));
            Vec3 origin, direction;
            camera.ray(x, y, width, height, origin, direction);
            const int hit = pickPart(scene, origin, direction);
            ASSERT_GE(hit, 0) << id << " at " << yaw;
            // The integrated graphics sit on the processor, so either is right there.
            const std::string found = scene.parts[static_cast<std::size_t>(hit)].id;
            EXPECT_TRUE(found == id || (std::string(id) == "cpu" && found == "gpu1")) << id << " at " << yaw << ": " << found;
        }
    }
}

TEST(PcCamera, OrbitAndZoomStayWithinTheirLimits) {
    Camera camera;
    camera.orbit(1000, 1000);
    EXPECT_EQ(camera.yaw, kYawLimit);
    EXPECT_EQ(camera.pitch, kPitchMax);
    camera.orbit(-1000, -1000);
    EXPECT_EQ(camera.yaw, -kYawLimit);
    EXPECT_EQ(camera.pitch, kPitchMin);
    camera.zoom(0.001f, 1000);
    EXPECT_FLOAT_EQ(camera.distance, 350);
    camera.zoom(1000, 1000);
    EXPECT_FLOAT_EQ(camera.distance, 1700);
}

TEST(PcMesh, TrianglesHaveUnitNormals) {
    const Scene scene = buildScene(machine({.drives = 4}));
    std::vector<Vertex> triangles, edges;
    for (const auto& prim : scene.prims) {
        appendTriangles(prim, triangles);
        appendEdges(prim, edges);
    }
    ASSERT_GT(triangles.size(), 1000u);
    EXPECT_EQ(triangles.size() % 3, 0u);
    EXPECT_EQ(edges.size() % 2, 0u);
    for (const auto& v : triangles) {
        const float n = std::sqrt(v.nx * v.nx + v.ny * v.ny + v.nz * v.nz);
        ASSERT_NEAR(n, 1.0f, 0.01f);
        ASSERT_TRUE(std::isfinite(v.x + v.y + v.z));
    }
}

TEST(PcScene, TheFlowViewAddsATilePerProcessorAndAnUndetectableSupply) {
    PcModel model = machine();
    model.links.push_back({"psu", "board", PcLinkKind::Power, ""});
    model.links.push_back({"psu", "gpu0", PcLinkKind::Power, ""});
    SceneOptions options;
    options.coreBusy.assign(32, 50.0);
    options.coreBusy.front() = 100.0;
    options.power = true;
    const Scene scene = buildScene(model, options);
    int tiles = 0;
    for (const auto& prim : scene.prims) tiles += prim.level >= 0;
    EXPECT_EQ(tiles, 32);
    const int supply = scene.partIndex("psu");
    ASSERT_GE(supply, 0);
    EXPECT_EQ(scene.parts[static_cast<std::size_t>(supply)].note, "not detectable");
    int power = 0;
    for (const auto& cable : scene.cables) power += cable.kind == PcLinkKind::Power;
    EXPECT_EQ(power, 2);
    EXPECT_EQ(buildScene(model).partIndex("psu"), -1);
}
