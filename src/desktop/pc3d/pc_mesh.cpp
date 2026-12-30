#include "pc_mesh.h"

#include <array>
#include <numbers>

namespace ludoris::desktop::pc3d {
namespace {

constexpr float kPi = std::numbers::pi_v<float>;

Vertex vertex(const Vec3& p, const Vec3& n, float u = 0, float v = 0) { return {p.x, p.y, p.z, n.x, n.y, n.z, u, v}; }

void quad(std::vector<Vertex>& out, const Vertex& a, const Vertex& b, const Vertex& c, const Vertex& d) {
    out.insert(out.end(), {a, b, c, a, c, d});
}

float at(const Vec3& v, int axis) { return axis == 0 ? v.x : axis == 1 ? v.y : v.z; }
Vec3 unit(int axis, float sign = 1) { return axis == 0 ? Vec3{sign, 0, 0} : axis == 1 ? Vec3{0, sign, 0} : Vec3{0, 0, sign}; }

// One grid per face. With a radius the points are pulled onto rounded corners.
void box(const Prim& prim, float radius, std::vector<Vertex>& out) {
    const Vec3 half = prim.size * 0.5f;
    const float r = std::min({radius, half.x, half.y, half.z});
    const Vec3 inner{half.x - r, half.y - r, half.z - r};
    const auto steps = [r](float h) {
        std::vector<float> s{-h};
        if (r > 0) {
            for (const float t : {0.67f, 0.33f}) s.push_back(-h + r * (1 - t));
            s.push_back(-h + r);
            s.push_back(h - r);
            for (const float t : {0.33f, 0.67f}) s.push_back(h - r * (1 - t));
        }
        s.push_back(h);
        return s;
    };
    for (int axis = 0; axis < 3; ++axis) {
        const int u = (axis + 1) % 3, v = (axis + 2) % 3;
        const auto us = steps(at(half, u)), vs = steps(at(half, v));
        for (const float side : {-1.0f, 1.0f}) {
            const auto point = [&](float a, float b) {
                Vec3 p = unit(axis, side * at(half, axis)) + unit(u, a) + unit(v, b);
                Vec3 n = unit(axis, side);
                if (r > 0) {
                    const Vec3 core{std::clamp(p.x, -inner.x, inner.x), std::clamp(p.y, -inner.y, inner.y),
                                    std::clamp(p.z, -inner.z, inner.z)};
                    n = normalized(p - core);
                    p = core + n * r;
                }
                return vertex(prim.center + p, n);
            };
            for (std::size_t i = 0; i + 1 < us.size(); ++i)
                for (std::size_t j = 0; j + 1 < vs.size(); ++j) {
                    const Vertex a = point(us[i], vs[j]), b = point(us[i + 1], vs[j]), c = point(us[i + 1], vs[j + 1]),
                                 d = point(us[i], vs[j + 1]);
                    if (side > 0) quad(out, a, b, c, d);
                    else quad(out, a, d, c, b);
                }
        }
    }
}

int sides(float diameter) { return std::clamp(static_cast<int>(diameter / 2), 12, 40); }

void cylinder(const Prim& prim, std::vector<Vertex>& out) {
    const int u = (prim.axis + 2) % 3, v = (prim.axis + 1) % 3;
    const float radius = prim.size.x / 2, half = prim.size.y / 2;
    const int n = sides(prim.size.x);
    for (int i = 0; i < n; ++i) {
        const float a = 2 * kPi * static_cast<float>(i) / n, z = 2 * kPi * static_cast<float>(i + 1) / n;
        const Vec3 na = unit(u) * std::cos(a) + unit(v) * std::sin(a);
        const Vec3 nz = unit(u) * std::cos(z) + unit(v) * std::sin(z);
        const Vec3 low = prim.center - unit(prim.axis) * half, high = prim.center + unit(prim.axis) * half;
        quad(out, vertex(low + na * radius, na), vertex(low + nz * radius, nz), vertex(high + nz * radius, nz),
             vertex(high + na * radius, na));
        out.insert(out.end(), {vertex(high, unit(prim.axis)), vertex(high + na * radius, unit(prim.axis)),
                               vertex(high + nz * radius, unit(prim.axis))});
        out.insert(out.end(), {vertex(low, unit(prim.axis, -1)), vertex(low + nz * radius, unit(prim.axis, -1)),
                               vertex(low + na * radius, unit(prim.axis, -1))});
    }
}

// The path with its corners rounded off.
std::vector<Vec3> smoothed(const std::vector<Vec3>& path) {
    if (path.size() < 3) return path;
    std::vector<Vec3> out{path.front()};
    for (std::size_t i = 1; i + 1 < path.size(); ++i) {
        const Vec3 in = path[i] - path[i - 1], next = path[i + 1] - path[i];
        const float r = std::min({14.0f, length(in) / 2, length(next) / 2});
        const Vec3 a = path[i] - normalized(in) * r, z = path[i] + normalized(next) * r;
        for (int s = 0; s <= 6; ++s) {
            const float t = static_cast<float>(s) / 6;
            out.push_back(a * ((1 - t) * (1 - t)) + path[i] * (2 * t * (1 - t)) + z * (t * t));
        }
    }
    out.push_back(path.back());
    return out;
}

void tube(const Prim& prim, std::vector<Vertex>& out) {
    constexpr int kSides = 8;
    const auto path = smoothed(prim.path);
    if (path.size() < 2) return;
    std::vector<std::array<Vertex, kSides>> rings;
    Vec3 side{};
    float travelled = 0;
    for (std::size_t i = 0; i < path.size(); ++i) {
        if (i > 0) travelled += length(path[i] - path[i - 1]);
        const Vec3 ahead = i + 1 < path.size() ? path[i + 1] - path[i] : path[i] - path[i - 1];
        const Vec3 back = i > 0 ? path[i] - path[i - 1] : ahead;
        Vec3 along = normalized(normalized(ahead) + normalized(back));
        if (length(ahead) < 1e-4f) along = normalized(back);
        // Keep the ring from twisting: carry the side direction along the path.
        if (i == 0) side = normalized(cross(along, std::abs(along.y) < 0.9f ? Vec3{0, 1, 0} : Vec3{1, 0, 0}));
        else side = normalized(side - along * dot(side, along));
        const Vec3 other = cross(along, side);
        std::array<Vertex, kSides> ring;
        for (int s = 0; s < kSides; ++s) {
            const float a = 2 * kPi * static_cast<float>(s) / kSides;
            const Vec3 n = side * std::cos(a) + other * std::sin(a);
            ring[static_cast<std::size_t>(s)] = vertex(path[i] + n * prim.radius, n, travelled, static_cast<float>(s) / kSides);
        }
        rings.push_back(ring);
    }
    for (std::size_t i = 0; i + 1 < rings.size(); ++i)
        for (int s = 0; s < kSides; ++s) {
            const auto a = static_cast<std::size_t>(s), z = static_cast<std::size_t>((s + 1) % kSides);
            quad(out, rings[i][a], rings[i][z], rings[i + 1][z], rings[i + 1][a]);
        }
}

void shadow(const Prim& prim, std::vector<Vertex>& out) {
    const int u = (prim.axis + 1) % 3, v = (prim.axis + 2) % 3;
    const Vec3 half = prim.size * 0.5f;
    const Vec3 n = unit(prim.axis);
    const auto corner = [&](float a, float b) {
        return vertex(prim.center + unit(u, a * at(half, u)) + unit(v, b * at(half, v)), n, a, b);
    };
    quad(out, corner(-1, -1), corner(1, -1), corner(1, 1), corner(-1, 1));
}

void line(std::vector<Vertex>& out, const Vec3& a, const Vec3& b) {
    out.push_back(vertex(a, {0, 0, 1}));
    out.push_back(vertex(b, {0, 0, 1}));
}

}  // namespace

void appendTriangles(const Prim& prim, std::vector<Vertex>& out) {
    switch (prim.shape) {
        case Shape::Box: box(prim, 0, out); break;
        case Shape::RoundedBox: box(prim, prim.radius, out); break;
        case Shape::Cylinder: cylinder(prim, out); break;
        case Shape::Tube: tube(prim, out); break;
        case Shape::Shadow: shadow(prim, out); break;
    }
}

void appendBoxEdges(const Box& b, std::vector<Vertex>& out) {
    if (!b.valid()) return;
    const auto corner = [&b](int i) {
        return Vec3{i & 1 ? b.max.x : b.min.x, i & 2 ? b.max.y : b.min.y, i & 4 ? b.max.z : b.min.z};
    };
    for (int i = 0; i < 8; ++i)
        for (const int bit : {1, 2, 4})
            if (!(i & bit)) line(out, corner(i), corner(i | bit));
}

void appendEdges(const Prim& prim, std::vector<Vertex>& out) {
    if (prim.shape == Shape::Box) {
        appendBoxEdges(Box::around(prim.center, prim.size + Vec3{0.3f, 0.3f, 0.3f}), out);
    } else if (prim.shape == Shape::Cylinder) {
        const int u = (prim.axis + 2) % 3, v = (prim.axis + 1) % 3;
        const float radius = prim.size.x / 2 + 0.2f;
        const int n = sides(prim.size.x);
        const Vec3 top = prim.center + unit(prim.axis) * (prim.size.y / 2 + 0.2f);
        for (int i = 0; i < n; ++i) {
            const float a = 2 * kPi * static_cast<float>(i) / n, z = 2 * kPi * static_cast<float>(i + 1) / n;
            line(out, top + (unit(u) * std::cos(a) + unit(v) * std::sin(a)) * radius,
                 top + (unit(u) * std::cos(z) + unit(v) * std::sin(z)) * radius);
        }
    } else if (prim.shape == Shape::RoundedBox) {
        // Only the two large faces, set in by the corner radius, so the outline follows the rounded shape.
        const Vec3 half = prim.size * 0.5f;
        const int thin = half.x <= half.y && half.x <= half.z ? 0 : half.y <= half.z ? 1 : 2;
        const int u = (thin + 1) % 3, v = (thin + 2) % 3;
        const float r = prim.radius * 0.6f;
        for (const float side : {-1.0f, 1.0f}) {
            const auto p = [&](float a, float b) {
                return prim.center + unit(thin, side * (at(half, thin) + 0.2f)) + unit(u, a * (at(half, u) - r)) +
                       unit(v, b * (at(half, v) - r));
            };
            line(out, p(-1, -1), p(1, -1));
            line(out, p(1, -1), p(1, 1));
            line(out, p(1, 1), p(-1, 1));
            line(out, p(-1, 1), p(-1, -1));
        }
    }
}

}  // namespace ludoris::desktop::pc3d
