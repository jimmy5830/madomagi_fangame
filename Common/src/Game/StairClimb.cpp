#include "Common/Game/StairClimb.h"

#include <algorithm>
#include <cmath>

namespace game
{

namespace
{

using T = StairClimbTuning;

struct Local
{
    float x;
    float z;
};

// World -> stair space (the inverse of the stair's RotationY(yaw) then its position).
[[nodiscard]] Local ToStair(const StairSpot& stair, const math::Vec3& p) noexcept
{
    const float c = std::cos(stair.yaw);
    const float s = std::sin(stair.yaw);
    const float dx = p.x - stair.position.x;
    const float dz = p.z - stair.position.z;
    return {dx * c - dz * s, dx * s + dz * c};
}

[[nodiscard]] math::Vec3 FromStair(const StairSpot& stair, float x, float y, float z) noexcept
{
    const float c = std::cos(stair.yaw);
    const float s = std::sin(stair.yaw);
    return {stair.position.x + x * c + z * s, stair.position.y + y, stair.position.z - x * s + z * c};
}

// Root height over the flight: on the line through the step nosings, lifted by kRootLift, capped at the landing.
[[nodiscard]] float FlightHeight(float z) noexcept
{
    return std::clamp(z * (T::kRise / T::kRun) + T::kRootLift, 0.0f, T::kLandingHeight);
}

} // namespace

StairClimbTimes StairClimbTimesFrom(const StairSpot& stair, const math::Vec3& startFeet) noexcept
{
    const Local start = ToStair(stair, startFeet);
    const float approach = std::hypot(start.x, start.z - T::kClimbStartZ);
    return {approach / T::kWalkSpeed, (T::kClimbEndZ - T::kClimbStartZ) / T::kClimbSpeed,
            (T::kArchZ - T::kClimbEndZ) / T::kWalkSpeed};
}

StairClimbPose EvaluateStairClimb(const StairSpot& stair, const math::Vec3& startFeet, float seconds) noexcept
{
    const StairClimbTimes times = StairClimbTimesFrom(stair, startFeet);
    float t = std::max(seconds, 0.0f);

    if (t < times.approach)
    {
        // Straight to the foot of the flight, facing where she walks (the pad lies in front of the steps, so that
        // is close to the climb direction already).
        const Local start = ToStair(stair, startFeet);
        const float u = t / times.approach;
        const float x = start.x * (1.0f - u);
        const float z = start.z + (T::kClimbStartZ - start.z) * u;
        const float yaw = stair.yaw + std::atan2(-start.x, T::kClimbStartZ - start.z);
        return {FromStair(stair, x, 0.0f, z), yaw, StairClimbMotion::Walk};
    }
    t -= times.approach;
    if (t < times.climb)
    {
        const float z = T::kClimbStartZ + T::kClimbSpeed * t;
        return {FromStair(stair, 0.0f, FlightHeight(z), z), stair.yaw, StairClimbMotion::Climb};
    }
    t -= times.climb;
    if (t < times.landing)
    {
        const float z = T::kClimbEndZ + T::kWalkSpeed * t;
        return {FromStair(stair, 0.0f, T::kLandingHeight, z), stair.yaw, StairClimbMotion::Walk};
    }
    return {FromStair(stair, 0.0f, T::kLandingHeight, T::kArchZ), stair.yaw, StairClimbMotion::Idle};
}

StairClimbPose EvaluateStairwellArrival(const StairwellSpot& stairwell, float seconds) noexcept
{
    using W = StairwellTuning;
    const StairSpot flight{stairwell.position, stairwell.yaw, {}, {}, 0};
    float t = std::max(seconds, 0.0f);

    const float approach = (T::kClimbStartZ - W::kStartZ) / T::kWalkSpeed;
    if (t < approach)
    {
        const float z = W::kStartZ + T::kWalkSpeed * t;
        return {FromStair(flight, 0.0f, 0.0f, z), stairwell.yaw, StairClimbMotion::Walk};
    }
    t -= approach;
    const float climb = (T::kClimbEndZ - T::kClimbStartZ) / T::kClimbSpeed;
    if (t < climb)
    {
        const float z = T::kClimbStartZ + T::kClimbSpeed * t;
        return {FromStair(flight, 0.0f, FlightHeight(z), z), stairwell.yaw, StairClimbMotion::Climb};
    }
    t -= climb;
    const float z = std::min(T::kClimbEndZ + T::kWalkSpeed * t, W::kWalkOutZ);
    return {FromStair(flight, 0.0f, W::kDepth, z), stairwell.yaw,
            z < W::kWalkOutZ ? StairClimbMotion::Walk : StairClimbMotion::Idle};
}

} // namespace game
