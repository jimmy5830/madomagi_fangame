#include "Common/Collision/Intersect.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace collision
{

using math::Clamp;
using math::Dot;
using math::kEpsilon;
using math::LengthSq;
using math::Vec3;

namespace
{

[[nodiscard]] float ClosestParamOnSegment(const Segment& seg, const Vec3& p) noexcept
{
    const Vec3 ab = seg.b - seg.a;
    const float lenSq = LengthSq(ab);
    return lenSq > kEpsilon ? Clamp(Dot(p - seg.a, ab) / lenSq, 0.0f, 1.0f) : 0.0f;
}

[[nodiscard]] Vec3 PointAt(const Segment& seg, float t) noexcept { return seg.a + (seg.b - seg.a) * t; }

[[nodiscard]] float DistanceSqSegmentPoint(const Segment& seg, const Vec3& p) noexcept
{
    return LengthSq(p - PointAt(seg, ClosestParamOnSegment(seg, p)));
}

} // namespace

ClosestPoints ClosestPointsSegmentSegment(const Segment& s1, const Segment& s2) noexcept
{
    const Vec3 d1 = s1.b - s1.a;
    const Vec3 d2 = s2.b - s2.a;
    const Vec3 r = s1.a - s2.a;
    const float a = LengthSq(d1);
    const float e = LengthSq(d2);
    const float f = Dot(d2, r);

    float s = 0.0f;
    float t = 0.0f;

    if (a <= kEpsilon && e <= kEpsilon)
    {
        // both degenerate to points
    }
    else if (a <= kEpsilon)
    {
        t = Clamp(f / e, 0.0f, 1.0f);
    }
    else
    {
        const float c = Dot(d1, r);
        if (e <= kEpsilon)
        {
            s = Clamp(-c / a, 0.0f, 1.0f);
        }
        else
        {
            const float b = Dot(d1, d2);
            const float denom = a * e - b * b; // >= 0
            s = denom > kEpsilon ? Clamp((b * f - c * e) / denom, 0.0f, 1.0f) : 0.0f;
            t = (b * s + f) / e;
            if (t < 0.0f)
            {
                t = 0.0f;
                s = Clamp(-c / a, 0.0f, 1.0f);
            }
            else if (t > 1.0f)
            {
                t = 1.0f;
                s = Clamp((b - c) / a, 0.0f, 1.0f);
            }
        }
    }

    const Vec3 p1 = s1.a + d1 * s;
    const Vec3 p2 = s2.a + d2 * t;
    return {s, t, p1, p2, LengthSq(p1 - p2)};
}

Vec3 ClosestPointOnObb(const Obb& obb, const Vec3& point) noexcept
{
    const Vec3 d = point - obb.center;
    const float extents[3] = {obb.halfExtents.x, obb.halfExtents.y, obb.halfExtents.z};

    Vec3 result = obb.center;
    for (int i = 0; i < 3; ++i)
    {
        const float dist = Clamp(Dot(d, obb.axes[i]), -extents[i], extents[i]);
        result += obb.axes[i] * dist;
    }
    return result;
}

bool SweptSphereVsCapsule(const Segment& path, float radius, const Capsule& capsule, SweepHit& outHit) noexcept
{
    const float combined = radius + capsule.radius;
    const float combinedSq = combined * combined;
    const Segment axis{capsule.a, capsule.b};

    const ClosestPoints cp = ClosestPointsSegmentSegment(path, axis);
    if (cp.distanceSq > combinedSq)
    {
        return false;
    }

    // Already overlapping at the start of the sweep.
    if (DistanceSqSegmentPoint(axis, path.a) <= combinedSq)
    {
        outHit = {0.0f, path.a};
        return true;
    }

    // Distance from path(t) to the capsule axis is convex in t, so the first contact lies in
    // [0, cp.s] and the distance is monotonically decreasing there: bisect for the boundary.
    float lo = 0.0f;   // outside
    float hi = cp.s;   // inside
    for (int i = 0; i < 24; ++i) // 2^-24 ~ float precision
    {
        const float mid = 0.5f * (lo + hi);
        if (DistanceSqSegmentPoint(axis, PointAt(path, mid)) <= combinedSq)
        {
            hi = mid;
        }
        else
        {
            lo = mid;
        }
    }

    outHit = {hi, PointAt(path, hi)};
    return true;
}

bool SweptSphereVsAabb(const Segment& path, float radius, const Vec3& boxMin, const Vec3& boxMax,
                       SweepHit& outHit) noexcept
{
    const Vec3 d = path.b - path.a;
    const float origin[3]{path.a.x, path.a.y, path.a.z};
    const float delta[3]{d.x, d.y, d.z};
    const float lo[3]{boxMin.x - radius, boxMin.y - radius, boxMin.z - radius};
    const float hi[3]{boxMax.x + radius, boxMax.y + radius, boxMax.z + radius};
    float enter = 0.0f;
    float leave = 1.0f;
    for (int axis = 0; axis < 3; ++axis)
    {
        if (std::fabs(delta[axis]) < 1e-8f)
        {
            if (origin[axis] < lo[axis] || origin[axis] > hi[axis])
            {
                return false; // parallel to this slab and outside it
            }
            continue;
        }
        const float inv = 1.0f / delta[axis];
        float t0 = (lo[axis] - origin[axis]) * inv;
        float t1 = (hi[axis] - origin[axis]) * inv;
        if (t0 > t1)
        {
            std::swap(t0, t1);
        }
        enter = std::max(enter, t0);
        leave = std::min(leave, t1);
        if (enter > leave)
        {
            return false;
        }
    }
    outHit = {enter, PointAt(path, enter)};
    return true;
}

bool ObbVsCapsule(const Obb& obb, const Capsule& capsule) noexcept
{
    // Distance from a point on the capsule axis to a convex box is convex in the segment
    // parameter, so a ternary search converges to the global minimum.
    const Segment axis{capsule.a, capsule.b};
    const auto distSq = [&](float t) {
        const Vec3 p = PointAt(axis, t);
        return LengthSq(p - ClosestPointOnObb(obb, p));
    };

    float lo = 0.0f;
    float hi = 1.0f;
    for (int i = 0; i < 32; ++i)
    {
        const float m1 = lo + (hi - lo) / 3.0f;
        const float m2 = hi - (hi - lo) / 3.0f;
        if (distSq(m1) < distSq(m2))
        {
            hi = m2;
        }
        else
        {
            lo = m1;
        }
    }

    const float best = distSq(0.5f * (lo + hi));
    return best <= capsule.radius * capsule.radius;
}

bool SphereVsCapsule(const Sphere& sphere, const Capsule& capsule) noexcept
{
    const float r = sphere.radius + capsule.radius;
    return DistanceSqSegmentPoint({capsule.a, capsule.b}, sphere.center) <= r * r;
}

} // namespace collision
