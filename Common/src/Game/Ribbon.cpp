#include "Common/Game/Ribbon.h"

#include "Common/Collision/Intersect.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace game
{

namespace
{

// True if the straight line from `from` to `to` passes through a wall. A wall the hand is already inside (against a
// pillar) does not count: it hides nothing.
[[nodiscard]] bool Blocked(const math::Vec3& from, const math::Vec3& to, std::span<const WallBox> walls) noexcept
{
    const collision::Segment line{from, to};
    for (const WallBox& wall : walls)
    {
        const bool inside = from.x >= wall.min.x && from.x <= wall.max.x && from.y >= wall.min.y &&
                            from.y <= wall.max.y && from.z >= wall.min.z && from.z <= wall.max.z;
        collision::SweepHit hit{};
        if (!inside && collision::SweptSphereVsAabb(line, 0.0f, wall.min, wall.max, hit) && hit.t < 1.0f)
        {
            return true;
        }
    }
    return false;
}

} // namespace

std::optional<RibbonTarget> FindRibbonTarget(const math::Vec3& rayOrigin, const math::Vec3& rayDir,
                                             const math::Vec3& hand, std::span<const StickSpot> sticks,
                                             std::span<const WallBox> walls) noexcept
{
    using Tuning = RibbonTuning;
    // The camera ray is a little longer than the range: it starts beside her, the throw from her hand.
    constexpr float kRayLength = Tuning::kMaxRange + 5.0f;
    const collision::Segment ray{rayOrigin, rayOrigin + rayDir * kRayLength};

    std::optional<RibbonTarget> best;
    float bestScore = 1.0f; // aim error / tolerance; must stay below 1
    for (std::size_t i = 0; i < sticks.size(); ++i)
    {
        const math::Vec3& foot = sticks[i].position;
        const collision::Segment axis{foot + math::Vec3{0.0f, Tuning::kWrapMinHeight, 0.0f},
                                      foot + math::Vec3{0.0f, Tuning::kStickHeight - Tuning::kWrapTopMargin, 0.0f}};
        const collision::ClosestPoints closest = collision::ClosestPointsSegmentSegment(ray, axis);
        if (closest.s <= 0.0f)
        {
            continue; // behind the camera ray's start
        }
        const float tolerance = Tuning::kAimTolerance + Tuning::kAimToleranceSlope * closest.s * kRayLength;
        const float score = std::sqrt(closest.distanceSq) / tolerance;
        if (score >= bestScore)
        {
            continue;
        }
        const math::Vec3 wrap = closest.p2;
        const float distance = math::Length(wrap - hand);
        if (distance > Tuning::kMaxRange || Blocked(hand, wrap, walls))
        {
            continue;
        }
        bestScore = score;
        best = RibbonTarget{static_cast<std::uint8_t>(i), wrap, distance};
    }
    return best;
}

RibbonPull MakeRibbonPull(const math::Vec3& feet, const StickSpot& stick, const math::Vec3& wrapPoint) noexcept
{
    using Tuning = RibbonTuning;
    // Stop on her side of the stick, so she arrives beside it facing it instead of passing through.
    math::Vec3 away{feet.x - stick.position.x, 0.0f, feet.z - stick.position.z};
    const float awayLength = math::Length(away);
    away = awayLength > 1e-4f ? away * (1.0f / awayLength) : math::Vec3{0.0f, 0.0f, -1.0f};
    const math::Vec3 end{stick.position.x + away.x * Tuning::kStopDistance,
                         std::max(stick.position.y, wrapPoint.y - Tuning::kHangBelowWrap), // not below its floor
                         stick.position.z + away.z * Tuning::kStopDistance};
    const float length = math::Length(end - feet);
    return {.start = feet,
            .end = end,
            .seconds = std::max(Tuning::kMinPullSeconds, length / Tuning::kPullSpeed),
            .lift = Tuning::kPullArc * length,
            .lead = stick.position.y - feet.y > Tuning::kLedgeRise ? Tuning::kLedgeLead : 0.0f};
}

math::Vec3 EvaluateRibbonPull(const RibbonPull& pull, float elapsed) noexcept
{
    const float t = pull.seconds > 0.0f ? std::clamp(elapsed / pull.seconds, 0.0f, 1.0f) : 1.0f;
    const auto smooth = [](float x) {
        x = std::clamp(x, 0.0f, 1.0f);
        return x * x * (3.0f - 2.0f * x); // the ribbon tightens, she flies, she slows at the stick
    };
    const float u = smooth(t);
    // Up onto a ledge (lead > 0): she rises first and swings over its edge after, instead of through it.
    const float rise = pull.lead > 0.0f ? smooth(t / (1.0f - pull.lead)) : u;
    const float across = pull.lead > 0.0f ? smooth((t - pull.lead) / (1.0f - pull.lead)) : u;
    const math::Vec3 delta = pull.end - pull.start;
    return pull.start + math::Vec3{delta.x * across, delta.y * rise + pull.lift * std::sin(std::numbers::pi_v<float> * u),
                                   delta.z * across};
}

} // namespace game
