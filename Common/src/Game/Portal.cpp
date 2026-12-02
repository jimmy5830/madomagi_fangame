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

} // namespace game
