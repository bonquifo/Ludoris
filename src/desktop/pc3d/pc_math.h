#pragma once
// The few vector operations the drawing needs. Units are millimetres; x is right, y is up, z is towards the viewer.
#include <algorithm>
#include <cmath>

namespace ludoris::desktop::pc3d {

struct Vec3 {
    float x = 0, y = 0, z = 0;
    Vec3 operator+(const Vec3& o) const { return {x + o.x, y + o.y, z + o.z}; }
    Vec3 operator-(const Vec3& o) const { return {x - o.x, y - o.y, z - o.z}; }
    Vec3 operator*(float s) const { return {x * s, y * s, z * s}; }
    bool operator==(const Vec3&) const = default;
};

inline float dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec3 cross(const Vec3& a, const Vec3& b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
inline float length(const Vec3& v) { return std::sqrt(dot(v, v)); }
inline Vec3 normalized(const Vec3& v) {
    const float l = length(v);
    return l > 0 ? v * (1.0f / l) : Vec3{0, 0, 1};
}

// An axis-aligned box.
struct Box {
    Vec3 min{1e9f, 1e9f, 1e9f};
    Vec3 max{-1e9f, -1e9f, -1e9f};
    bool valid() const { return min.x <= max.x; }
    Vec3 center() const { return (min + max) * 0.5f; }
    Vec3 size() const { return max - min; }
    void add(const Vec3& p) {
        min = {std::min(min.x, p.x), std::min(min.y, p.y), std::min(min.z, p.z)};
        max = {std::max(max.x, p.x), std::max(max.y, p.y), std::max(max.z, p.z)};
    }
    void add(const Box& b) {
        if (!b.valid()) return;
        add(b.min);
        add(b.max);
    }
    static Box around(const Vec3& center, const Vec3& size) {
        Box b;
        b.min = center - size * 0.5f;
        b.max = center + size * 0.5f;
        return b;
    }
};

}  // namespace ludoris::desktop::pc3d
