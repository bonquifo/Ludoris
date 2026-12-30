#pragma once
// Triangles and edge lines for the solids of a scene.
#include "pc_scene.h"

#include <cstdint>
#include <vector>

namespace ludoris::desktop::pc3d {

struct Vertex {
    float x, y, z;
    float nx, ny, nz;
    float u, v;   // tubes: length along the tube in mm, and around it; shadows: -1..1 across the patch
};

// Appends the triangles of one solid (three vertices each).
void appendTriangles(const Prim& prim, std::vector<Vertex>& out);
// Appends the outline of a box or a round part as line pairs; tubes and shadows have none.
void appendEdges(const Prim& prim, std::vector<Vertex>& out);
// The twelve edges of a box.
void appendBoxEdges(const Box& box, std::vector<Vertex>& out);

}  // namespace ludoris::desktop::pc3d
