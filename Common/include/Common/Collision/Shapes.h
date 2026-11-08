#pragma once

// Collision primitives used by both classes:
//   - Frost Archer      : arrow = swept sphere along a Segment, tested against entity Capsules.
//   - Lightning Swordsman: slash volume = Obb, tested against entity Capsules; chain search via Sphere.

#include "Common/Math/MathTypes.h"

namespace collision
{

struct Segment
{
    math::Vec3 a;
    math::Vec3 b;
};

struct Sphere
{
    math::Vec3 center;
    float radius;
};

// Line-swept sphere: every point within `radius` of segment [a, b]. Standard character bound.
struct Capsule
{
    math::Vec3 a;
    math::Vec3 b;
    float radius;
};

// Oriented bounding box: center + 3 orthonormal axes + half extents along each axis.
struct Obb
{
    math::Vec3 center;
    math::Vec3 axes[3];
    math::Vec3 halfExtents;

    [[nodiscard]] static Obb FromRotation(const math::Vec3& center, const math::Vec3& halfExtents,
                                          const math::Quat& rotation) noexcept
    {
        return {center,
                {math::Rotate(rotation, {1.0f, 0.0f, 0.0f}), math::Rotate(rotation, {0.0f, 1.0f, 0.0f}),
                 math::Rotate(rotation, {0.0f, 0.0f, 1.0f})},
                halfExtents};
    }
};

} // namespace collision
