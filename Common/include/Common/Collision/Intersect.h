#pragma once

// Deterministic narrow-phase tests. Identical code runs on Client (prediction / VFX)
// and Server (authoritative validation) so both sides agree on hit results.

#include "Common/Collision/Shapes.h"

namespace collision
{

struct ClosestPoints
{
    float s;          // parameter on first segment  [0, 1]
    float t;          // parameter on second segment [0, 1]
    math::Vec3 p1;    // closest point on first segment
    math::Vec3 p2;    // closest point on second segment
    float distanceSq; // |p1 - p2|^2
};

// Closest points between two segments (Ericson, Real-Time Collision Detection 5.1.9).
[[nodiscard]] ClosestPoints ClosestPointsSegmentSegment(const Segment& s1, const Segment& s2) noexcept;

[[nodiscard]] math::Vec3 ClosestPointOnObb(const Obb& obb, const math::Vec3& point) noexcept;

struct SweepHit
{
    float t;             // normalized time of impact along the sweep [0, 1]
    math::Vec3 position; // point on the sweep path at impact
};

// Frost Archer: sphere of `radius` swept along `path` vs capsule.
// Returns the EARLIEST time of impact so the server can pick the first target hit.
[[nodiscard]] bool SweptSphereVsCapsule(const Segment& path, float radius, const Capsule& capsule,
                                        SweepHit& outHit) noexcept;

// Sphere of `radius` swept along `path` vs the axis-aligned box [boxMin, boxMax] (level walls): slab test on the box
// grown by `radius`, its rounded edges taken as square (a hair larger than exact). A path starting inside hits at 0.
[[nodiscard]] bool SweptSphereVsAabb(const Segment& path, float radius, const math::Vec3& boxMin,
                                     const math::Vec3& boxMax, SweepHit& outHit) noexcept;

// Lightning Swordsman: slash volume vs capsule.
[[nodiscard]] bool ObbVsCapsule(const Obb& obb, const Capsule& capsule) noexcept;

[[nodiscard]] bool SphereVsCapsule(const Sphere& sphere, const Capsule& capsule) noexcept;

} // namespace collision
