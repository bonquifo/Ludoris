#include "pc_camera.h"

#include <numbers>

namespace ludoris::desktop::pc3d {
namespace {

float radians(float degrees) { return degrees * std::numbers::pi_v<float> / 180.0f; }

}  // namespace

Vec3 Camera::eye() const { return target - forward() * distance; }

Vec3 Camera::forward() const {
    const float y = radians(yaw), p = radians(pitch);
    return Vec3{-std::sin(y) * std::cos(p), -std::sin(p), -std::cos(y) * std::cos(p)};
}

Vec3 Camera::right() const { return normalized(cross(forward(), Vec3{0, 1, 0})); }

Vec3 Camera::up() const { return cross(right(), forward()); }

void Camera::orbit(float yawBy, float pitchBy) {
    yaw = std::clamp(yaw + yawBy, -kYawLimit, kYawLimit);
    pitch = std::clamp(pitch + pitchBy, kPitchMin, kPitchMax);
}

void Camera::zoom(float factor, float fitDistance) {
    distance = std::clamp(distance * factor, fitDistance * 0.35f, fitDistance * 1.7f);
}

bool Camera::project(const Vec3& point, float width, float height, float& x, float& y) const {
    const Vec3 v = point - eye();
    const float depth = dot(v, forward());
    if (depth <= 1 || width <= 0 || height <= 0) return false;
    const float half = std::tan(radians(fovY) / 2);
    const float nx = dot(v, right()) / (depth * half * (width / height));
    const float ny = dot(v, up()) / (depth * half);
    x = (nx + 1) / 2 * width;
    y = (1 - ny) / 2 * height;
    return true;
}

void Camera::ray(float x, float y, float width, float height, Vec3& origin, Vec3& direction) const {
    const float half = std::tan(radians(fovY) / 2);
    const float nx = width > 0 ? x / width * 2 - 1 : 0;
    const float ny = height > 0 ? 1 - y / height * 2 : 0;
    origin = eye();
    direction = normalized(forward() + right() * (nx * half * (height > 0 ? width / height : 1)) + up() * (ny * half));
}

Camera fitCamera(const Box& bounds, float aspect) {
    Camera camera;
    if (!bounds.valid()) return camera;
    camera.target = bounds.center();
    // Far enough that every corner of the box is inside the view, from this direction.
    const float half = std::tan(radians(camera.fovY) / 2);
    const Vec3 f = camera.forward(), r = camera.right(), u = camera.up();
    float needed = 100;
    for (int i = 0; i < 8; ++i) {
        const Vec3 corner{i & 1 ? bounds.max.x : bounds.min.x, i & 2 ? bounds.max.y : bounds.min.y,
                          i & 4 ? bounds.max.z : bounds.min.z};
        const Vec3 v = corner - camera.target;
        const float across = std::abs(dot(v, r)) / (half * std::max(0.2f, aspect));
        const float upright = std::abs(dot(v, u)) / half;
        needed = std::max(needed, std::max(across, upright) - dot(v, f));
    }
    camera.distance = needed * 1.06f;
    return camera;
}

int pickPart(const Scene& scene, const Vec3& origin, const Vec3& direction) {
    int best = -1;
    float nearest = 1e12f;
    for (std::size_t i = 0; i < scene.parts.size(); ++i) {
        const Part& part = scene.parts[i];
        // The mainboard is behind everything on it, so it is only picked where nothing else is.
        if (!part.box.valid()) continue;
        float enter = 0, leave = 1e12f;
        const float o[3] = {origin.x, origin.y, origin.z}, d[3] = {direction.x, direction.y, direction.z};
        const float lo[3] = {part.box.min.x, part.box.min.y, part.box.min.z};
        const float hi[3] = {part.box.max.x, part.box.max.y, part.box.max.z};
        bool hit = true;
        for (int axis = 0; axis < 3 && hit; ++axis) {
            if (std::abs(d[axis]) < 1e-7f) {
                hit = o[axis] >= lo[axis] && o[axis] <= hi[axis];
                continue;
            }
            float a = (lo[axis] - o[axis]) / d[axis], z = (hi[axis] - o[axis]) / d[axis];
            if (a > z) std::swap(a, z);
            enter = std::max(enter, a);
            leave = std::min(leave, z);
            hit = enter <= leave;
        }
        if (!hit) continue;
        const float distance = part.kind == application::PcKind::Board ? enter + 1e9f : enter;
        if (distance < nearest) {
            nearest = distance;
            best = static_cast<int>(i);
        }
    }
    return best;
}

}  // namespace ludoris::desktop::pc3d
