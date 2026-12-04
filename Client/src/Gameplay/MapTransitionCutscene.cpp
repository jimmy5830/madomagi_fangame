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
    m_leave = Leave::Stair;
    m_exitMap = stair.exitMap;
    m_start = feet;
    m_times = game::StairClimbTimesFrom(stair, feet);
    m_phase = Phase::Playing;
    m_time = 0.0f;
    m_steppedThrough = false;
    m_arrived = false;
}

void MapTransitionCutscene::Start(const game::ExitGateSpot& gate, const math::Vec3& feet) noexcept
{
    m_exitGate = gate;
    m_leave = Leave::Gate;
    m_exitMap = gate.exitMap;
    m_start = feet;
    m_entrySeconds = game::GateEntrySeconds(gate, feet);
    m_phase = Phase::Playing;
    m_time = 0.0f;
    m_steppedThrough = false;
    m_arrived = false;
}

game::StairClimbPose MapTransitionCutscene::LeavePose(float seconds) const noexcept
{
    return m_leave == Leave::Gate ? game::EvaluateGateEntry(m_exitGate, m_start, seconds)
                                  : game::EvaluateStairClimb(m_stair, m_start, seconds);
}

void MapTransitionCutscene::StartArrival(const game::PortalSpot& portal) noexcept
{
    m_portal = portal;
    m_arrival = Arrival::Gate;
    BeginArrival();
}

void MapTransitionCutscene::StartArrival(const game::StairwellSpot& stairwell) noexcept
{
    m_stairwell = stairwell;
    m_arrival = Arrival::Stairwell;
    BeginArrival();
}

bool MapTransitionCutscene::StartMapArrival(const game::MapDefinition& map) noexcept
{
    if (!map.stairwells.empty())
    {
        StartArrival(map.stairwells.front());
        return true;
    }
    if (!map.portals.empty())
    {
        StartArrival(map.portals.front());
        return true;
    }
    return false;
}

void MapTransitionCutscene::BeginArrival() noexcept
{
    m_arrived = true;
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
        m_steppedThrough = m_arrival == Arrival::Gate && before < VeilCrossSeconds() && m_time >= VeilCrossSeconds();
        if (m_time >= ArrivalSeconds())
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

bool MapTransitionCutscene::SkipArrival() noexcept
{
    if (m_phase != Phase::Arrival && m_phase != Phase::Outro)
    {
        return false;
    }
    m_phase = Phase::Idle;
    m_time = 0.0f;
    m_steppedThrough = false;
    return true;
}

game::StairClimbPose MapTransitionCutscene::ArrivalEndPose() const noexcept
{
    return ArrivalPose(ArrivalSeconds());
}

CutsceneCamera MapTransitionCutscene::ArrivalEndCamera() const noexcept
{
    return {ArrivalYaw(), kGameplayPitch, kGameplayDistance, 50.0f};
}

float MapTransitionCutscene::ArrivalSeconds() const noexcept
{
    return m_arrival == Arrival::Gate ? game::PortalTuning::ArrivalSeconds() : game::StairwellTuning::ArrivalSeconds();
}

game::StairClimbPose MapTransitionCutscene::ArrivalPose(float seconds) const noexcept
{
    return m_arrival == Arrival::Gate ? game::EvaluatePortalArrival(m_portal, seconds)
                                      : game::EvaluateStairwellArrival(m_stairwell, seconds);
}

float MapTransitionCutscene::ArrivalYaw() const noexcept
{
    return m_arrival == Arrival::Gate ? m_portal.yaw : m_stairwell.yaw;
}

float MapTransitionCutscene::ArrivalPitch() const noexcept
{
    return m_arrival == Arrival::Gate ? kArrivalPitch : kStairwellPitch;
}

game::StairClimbPose MapTransitionCutscene::Pose() const noexcept
{
    switch (m_phase)
    {
    case Phase::Arrival:
        return ArrivalPose(m_time);
    case Phase::Outro:
        return ArrivalPose(ArrivalSeconds() + m_time);
    case Phase::Idle:
        if (m_arrived)
        {
            // The tick the outro ends on (CutsceneTick reads the pose after Tick): she stays where the arrival left her.
            return ArrivalPose(ArrivalSeconds() + kOutroSeconds);
        }
        return LeavePose(m_time);
    case Phase::Black:
        return LeavePose(m_time + FadeOutStart() + kFadeOutSeconds);
    default:
        return LeavePose(m_time);
    }
}

CutsceneCamera MapTransitionCutscene::Camera() const noexcept
{
    // Facing her: looking back along the gate's opening (or down the stairwell's steps), a little off to her left.
    const float facing = ArrivalYaw();
    const float arrivalYaw = facing + math::kPi - kArrivalYawOffset;
    const float arrivalPitch = ArrivalPitch();
    switch (m_phase)
    {
    case Phase::Arrival:
        // Already there when the picture appears (the snap happens in the dark): follow her exactly.
        return {arrivalYaw, arrivalPitch, kArrivalDistance, 50.0f};
    case Phase::Outro:
    {
        // Round her left side to behind her, out to the usual distance: the path is eased here, main follows it.
        const float u = SmoothStep(m_time / kOutroSeconds);
        const float yaw = arrivalYaw + AngleDelta(arrivalYaw, facing) * u;
        return {yaw, arrivalPitch + (kGameplayPitch - arrivalPitch) * u,
                kArrivalDistance + (kGameplayDistance - kArrivalDistance) * u, 50.0f};
    }
    default:
        if (m_leave == Leave::Gate)
        {
            return {LeavePose(0.0f).yaw, kGatePitch, kGateDistance, kCameraRate};
        }
        return {m_stair.yaw + kCameraYawOffset, kCameraPitch, kCameraDistance, kCameraRate};
    }
}

void MapTransitionCutscene::OnMapSwitched(const game::MapDefinition& map) noexcept
{
    if (StartMapArrival(map))
    {
        return;
    }
    m_phase = Phase::FadeIn;
    m_time = 0.0f;
}

float MapTransitionCutscene::FadeOutStart() const noexcept
{
    if (m_leave == Leave::Gate)
    {
        return kGateFadeAt * m_entrySeconds;
    }
    return m_times.approach + kFadeOutAtClimb * m_times.climb;
}

float MapTransitionCutscene::VeilCrossSeconds() const noexcept
{
    // She starts kArrivalStart behind the veil (local z 0) and walks at kArrivalSpeed.
    return -game::PortalTuning::kArrivalStart / game::PortalTuning::kArrivalSpeed;
}

float MapTransitionCutscene::VeilFlare() const noexcept
{
    if (m_phase != Phase::Arrival || m_arrival != Arrival::Gate)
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
