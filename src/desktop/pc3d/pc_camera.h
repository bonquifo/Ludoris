#pragma once
// An orbit camera around the drawing, and picking with a ray against each part's box. No GPU is read back.
#include "pc_scene.h"

namespace ludoris::desktop::pc3d {

struct Camera {
    float yaw = -24;     // degrees around the vertical axis; 0 looks straight at the front
    float pitch = 22;    // degrees above the horizon
    float distance = 1200;
    float fovY = 28;     // degrees
    Vec3 target;

    Vec3 eye() const;
    Vec3 forward() const;
    Vec3 right() const;
    Vec3 up() const;

    void orbit(float yawBy, float pitchBy);      // stays within the limits
    void zoom(float factor, float fitDistance);  // stays between close-up and far

    // Where a point lands in a view of this size, in pixels from the top left. False when it is behind the camera.
    bool project(const Vec3& point, float width, float height, float& x, float& y) const;
    // The ray from the eye through a pixel.
    void ray(float x, float y, float width, float height, Vec3& origin, Vec3& direction) const;
};

constexpr float kYawLimit = 70, kPitchMin = 4, kPitchMax = 62;

// The three-quarter view that shows all of `bounds` in a view of this shape.
Camera fitCamera(const Box& bounds, float aspect);

// The part whose box the ray meets first; -1 for none.
int pickPart(const Scene& scene, const Vec3& origin, const Vec3& direction);

}  // namespace ludoris::desktop::pc3d
