#include "Common/Game/Portal.h"

#include <algorithm>
#include <cmath>

namespace game
{

StairClimbPose EvaluatePortalArrival(const PortalSpot& portal, float seconds) noexcept
{
    using T = PortalTuning;
    const float t = std::clamp(seconds, 0.0f, T::ArrivalSeconds());
    const float z = T::kArrivalStart + T::kArrivalSpeed * t;
    const math::Vec3 forward{std::sin(portal.yaw), 0.0f, std::cos(portal.yaw)};
    return {portal.position + forward * z, portal.yaw,
            seconds < T::ArrivalSeconds() ? StairClimbMotion::Walk : StairClimbMotion::Idle};
}

bool InExitGate(const ExitGateSpot& gate, const math::Vec3& feet) noexcept
{
    const float fx = std::sin(gate.yaw);
    const float fz = std::cos(gate.yaw);
    const float dx = feet.x - gate.position.x;
    const float dz = feet.z - gate.position.z;
    const float along = dx * fx + dz * fz;
    const float across = dx * fz - dz * fx;
    return std::fabs(across) <= kExitGateTriggerHalf && std::fabs(along) <= kExitGateTriggerDepth &&
           feet.y >= gate.position.y - 0.1f && feet.y <= gate.position.y + 1.0f;
}

namespace
{

// Where the walk through `gate` from `start` ends: on the gate's middle line, kGateEntryThrough beyond the veil on
// the side she was not on.
[[nodiscard]] math::Vec3 GateEntryEnd(const ExitGateSpot& gate, const math::Vec3& start) noexcept
{
    const math::Vec3 forward{std::sin(gate.yaw), 0.0f, std::cos(gate.yaw)};
    const float side = math::Dot(start - gate.position, forward) >= 0.0f ? -1.0f : 1.0f;
    return gate.position + forward * (side * kGateEntryThrough);
}

} // namespace

float GateEntrySeconds(const ExitGateSpot& gate, const math::Vec3& startFeet) noexcept
{
    const math::Vec3 end = GateEntryEnd(gate, startFeet);
    const math::Vec3 flat{end.x - startFeet.x, 0.0f, end.z - startFeet.z};
    return std::max(math::Length(flat) / PortalTuning::kArrivalSpeed, 0.3f);
}

StairClimbPose EvaluateGateEntry(const ExitGateSpot& gate, const math::Vec3& startFeet, float seconds) noexcept
{
    const math::Vec3 end = GateEntryEnd(gate, startFeet);
    const float total = GateEntrySeconds(gate, startFeet);
    const float u = std::clamp(seconds / total, 0.0f, 1.0f);
    const math::Vec3 forward{std::sin(gate.yaw), 0.0f, std::cos(gate.yaw)};
    const float side = math::Dot(startFeet - gate.position, forward) >= 0.0f ? -1.0f : 1.0f;
    const math::Vec3 feet{startFeet.x + (end.x - startFeet.x) * u, gate.position.y,
                          startFeet.z + (end.z - startFeet.z) * u};
    const float yaw = std::atan2(forward.x * side, forward.z * side);
    return {feet, yaw, seconds < total ? StairClimbMotion::Walk : StairClimbMotion::Idle};
}

} // namespace game
