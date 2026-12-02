#include "Gameplay/MapTransitionCutscene.h"

#include "Common/Game/Portal.h"

#include <algorithm>

namespace client::gameplay
{

namespace
{

[[nodiscard]] float SmoothStep(float u) noexcept
{
    u = std::clamp(u, 0.0f, 1.0f);
    return u * u * (3.0f - 2.0f * u);
}

// Shortest signed turn from a to b, in (-pi, pi].
[[nodiscard]] float AngleDelta(float a, float b) noexcept
{
    float d = b - a;
    while (d > math::kPi)
    {
        d -= 2.0f * math::kPi;
    }
    while (d <= -math::kPi)
    {
        d += 2.0f * math::kPi;
    }
    return d;
}

} // namespace

void MapTransitionCutscene::Start(const game::StairSpot& stair, const math::Vec3& feet) noexcept
{
    m_stair = stair;
    m_start = feet;
    m_times = game::StairClimbTimesFrom(stair, feet);
    m_phase = Phase::Playing;
    m_time = 0.0f;
    m_steppedThrough = false;
}

void MapTransitionCutscene::StartArrival(const game::PortalSpot& portal) noexcept
{
    m_portal = portal;
    m_phase = Phase::Arrival;
    m_time = 0.0f;
    m_steppedThrough = false;
}

void MapTransitionCutscene::Tick(float dt) noexcept
{
    m_steppedThrough = false;
    if (m_phase == Phase::Idle)
    {
        return;
    }
    const float before = m_time;
    m_time += dt;
    switch (m_phase)
    {
    case Phase::Playing:
        if (m_time >= FadeOutStart() + kFadeOutSeconds)
        {
            // Dark: she keeps climbing unseen (Pose() goes on from the playing time) until the map changes.
            m_phase = Phase::Black;
            m_time = 0.0f;
        }
        break;
    case Phase::FadeIn:
        if (m_time >= kFadeInSeconds)
        {
            m_phase = Phase::Idle;
            m_time = 0.0f;
        }
        break;
    case Phase::Arrival:
        m_steppedThrough = before < VeilCrossSeconds() && m_time >= VeilCrossSeconds();
        if (m_time >= game::PortalTuning::ArrivalSeconds())
        {
            m_phase = Phase::Outro;
            m_time = 0.0f;
        }
        break;
    case Phase::Outro:
        if (m_time >= kOutroSeconds)
        {
            m_phase = Phase::Idle;
            m_time = 0.0f;
        }
        break;
    default:
        break;
    }
}

game::StairClimbPose MapTransitionCutscene::Pose() const noexcept
{
    switch (m_phase)
    {
    case Phase::Arrival:
        return game::EvaluatePortalArrival(m_portal, m_time);
    case Phase::Outro:
        return game::EvaluatePortalArrival(m_portal, game::PortalTuning::ArrivalSeconds() + m_time);
    case Phase::Black:
        return game::EvaluateStairClimb(m_stair, m_start, m_time + FadeOutStart() + kFadeOutSeconds);
    default:
        return game::EvaluateStairClimb(m_stair, m_start, m_time);
    }
}

CutsceneCamera MapTransitionCutscene::Camera() const noexcept
{
    // Facing her: looking back along the gate's opening, a little off to her left.
    const float arrivalYaw = m_portal.yaw + math::kPi - kArrivalYawOffset;
    switch (m_phase)
    {
    case Phase::Arrival:
        // Already there when the picture appears (the snap happens in the dark): follow her exactly.
        return {arrivalYaw, kArrivalPitch, kArrivalDistance, 50.0f};
    case Phase::Outro:
    {
        // Round her left side to behind her, out to the usual distance: the path is eased here, main follows it.
        const float u = SmoothStep(m_time / kOutroSeconds);
        const float yaw = arrivalYaw + AngleDelta(arrivalYaw, m_portal.yaw) * u;
        return {yaw, kArrivalPitch + (kGameplayPitch - kArrivalPitch) * u,
                kArrivalDistance + (kGameplayDistance - kArrivalDistance) * u, 50.0f};
    }
    default:
        return {m_stair.yaw + kCameraYawOffset, kCameraPitch, kCameraDistance, kCameraRate};
    }
}

void MapTransitionCutscene::OnMapSwitched(std::span<const game::PortalSpot> portals) noexcept
{
    if (!portals.empty())
    {
        StartArrival(portals.front());
        return;
    }
    m_phase = Phase::FadeIn;
    m_time = 0.0f;
}

float MapTransitionCutscene::FadeOutStart() const noexcept
{
    return m_times.approach + kFadeOutAtClimb * m_times.climb;
}

float MapTransitionCutscene::VeilCrossSeconds() const noexcept
{
    // She starts kArrivalStart behind the veil (local z 0) and walks at kArrivalSpeed.
    return -game::PortalTuning::kArrivalStart / game::PortalTuning::kArrivalSpeed;
}

float MapTransitionCutscene::VeilFlare() const noexcept
{
    if (m_phase != Phase::Arrival)
    {
        return 0.0f;
    }
    const float since = m_time - VeilCrossSeconds();
    if (since < 0.0f)
    {
        return 1.0f; // still inside: the veil burns at full
    }
    return 1.0f - SmoothStep(since / kVeilFlareSeconds);
}

float MapTransitionCutscene::Blackness() const noexcept
{
    switch (m_phase)
    {
    case Phase::Playing:
        return SmoothStep((m_time - FadeOutStart()) / kFadeOutSeconds);
    case Phase::Black:
        return 1.0f;
    case Phase::FadeIn:
        return 1.0f - SmoothStep(m_time / kFadeInSeconds);
    case Phase::Arrival:
        return 1.0f - SmoothStep(m_time / kArrivalFadeInSeconds);
    default:
        return 0.0f;
    }
}

float MapTransitionCutscene::Letterbox() const noexcept
{
    switch (m_phase)
    {
    case Phase::Playing:
        return SmoothStep(m_time / kLetterboxInSeconds);
    case Phase::Black:
    case Phase::Arrival:
        return 1.0f;
    case Phase::FadeIn:
        return 1.0f - SmoothStep(m_time / kFadeInSeconds);
    case Phase::Outro:
        return 1.0f - SmoothStep(m_time / kOutroSeconds);
    default:
        return 0.0f;
    }
}

} // namespace client::gameplay
