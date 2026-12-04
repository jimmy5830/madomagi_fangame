#include "Gameplay/RibbonGrapple.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace client::gameplay
{

using namespace DirectX;
using Tuning = game::RibbonTuning;

namespace
{

constexpr XMFLOAT4 kWhite{1.0f, 1.0f, 1.0f, 1.0f};

[[nodiscard]] float Smoothstep(float t) noexcept
{
    t = std::clamp(t, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

[[nodiscard]] math::Vec3 Lerp(const math::Vec3& a, const math::Vec3& b, float t) noexcept
{
    return a + (b - a) * t;
}

// RibbonBand (unit length along +Z from its origin) stretched from `from` to `to`.
[[nodiscard]] XMMATRIX BandWorld(const math::Vec3& from, const math::Vec3& to) noexcept
{
    const math::Vec3 span = to - from;
    const float length = math::Length(span);
    if (length < 1e-4f)
    {
        return XMMatrixScaling(0.0f, 0.0f, 0.0f);
    }
    const XMVECTOR z = XMVectorSet(span.x / length, span.y / length, span.z / length, 0.0f);
    // Any up that is not along the band; the band is a twisted strip, so its roll does not matter much.
    const XMVECTOR up = std::fabs(span.y / length) > 0.95f ? XMVectorSet(1.0f, 0.0f, 0.0f, 0.0f)
                                                           : XMVectorSet(0.0f, 1.0f, 0.0f, 0.0f);
    const XMVECTOR x = XMVector3Normalize(XMVector3Cross(up, z));
    const XMVECTOR y = XMVector3Cross(z, x);
    XMMATRIX basis{x, y, z, XMVectorSet(from.x, from.y, from.z, 1.0f)};
    return XMMatrixScaling(1.0f, 1.0f, length) * basis;
}

} // namespace

bool RibbonGrapple::Bind(const animation::Animator& animator, const CharacterBase& character)
{
    m_kit = character.Ribbon();
    Reset();
    if (m_kit.throwClip.empty() || !m_hand.Bind(animator, m_kit.hand))
    {
        m_hand.Bind(animator, {}); // unbind: no ribbon for this character
        return false;
    }
    return true;
}

void RibbonGrapple::Reset() noexcept
{
    Enter(RibbonPhase::Idle);
    m_wrapped = false;
    m_castTravel = 0.0f;
}

bool RibbonGrapple::CanThrow() const noexcept
{
    return Available() && (m_phase == RibbonPhase::Idle || m_phase == RibbonPhase::Release);
}

bool RibbonGrapple::Throw(const game::RibbonTarget& target, const game::StickSpot& stick,
                          const math::Vec3& feet) noexcept
{
    if (!CanThrow())
    {
        return false;
    }
    m_target = target;
    m_stick = stick;
    m_pullFeet = feet;
    m_castTravel = 0.0f;
    m_wrapped = false;
    Enter(RibbonPhase::Throw);
    return true;
}

void RibbonGrapple::Cancel() noexcept
{
    if (m_phase == RibbonPhase::Throw)
    {
        Enter(RibbonPhase::Idle); // still in her hand: nothing to reel back
    }
    else if (m_phase == RibbonPhase::Cast)
    {
        m_releaseTip = Tip();
        Enter(RibbonPhase::Release);
    }
}

void RibbonGrapple::Enter(RibbonPhase phase) noexcept
{
    m_phase = phase;
    m_phaseSeconds = 0.0f;
}

bool RibbonGrapple::ControlsPlayer() const noexcept
{
    return m_phase == RibbonPhase::Throw || m_phase == RibbonPhase::Cast || m_phase == RibbonPhase::Wrap ||
           m_phase == RibbonPhase::Pull;
}

void RibbonGrapple::Tick(float dt, const math::Vec3& feet) noexcept
{
    m_phaseSeconds += dt;
    switch (m_phase)
    {
    case RibbonPhase::Idle:
        return;

    case RibbonPhase::Throw:
        if (m_phaseSeconds >= kReleaseSeconds)
        {
            // Out of her hand where the hand is now (last rendered frame), straight at the wrap point.
            m_launch = m_handPosition;
            m_castTravel = 0.0f;
            Enter(RibbonPhase::Cast);
        }
        return;

    case RibbonPhase::Cast:
        m_castTravel += Tuning::kCastSpeed * dt;
        if (m_castTravel >= math::Length(m_target.wrapPoint - m_launch))
        {
            m_wrapped = true;
            Enter(RibbonPhase::Wrap);
        }
        return;

    case RibbonPhase::Wrap:
        if (m_phaseSeconds >= Tuning::kWrapSeconds)
        {
            m_pull = game::MakeRibbonPull(feet, m_stick, m_target.wrapPoint);
            m_pullFeet = feet;
            Enter(RibbonPhase::Pull);
        }
        return;

    case RibbonPhase::Pull:
        m_pullFeet = game::EvaluateRibbonPull(m_pull, m_phaseSeconds);
        if (m_phaseSeconds >= m_pull.seconds)
        {
            m_releaseTip = m_target.wrapPoint;
            Enter(RibbonPhase::Release);
        }
        return;

    case RibbonPhase::Release:
        if (m_phaseSeconds >= kUnwindSeconds)
        {
            m_wrapped = false;
            Enter(RibbonPhase::Idle);
        }
        return;
    }
}

float RibbonGrapple::FacingYaw(const math::Vec3& feet) const noexcept
{
    const float dx = m_stick.position.x - feet.x;
    const float dz = m_stick.position.z - feet.z;
    const float toStick = (dx * dx + dz * dz) > 1e-6f ? std::atan2(dx, dz) : 0.0f;
    return m_phase == RibbonPhase::Pull ? toStick : toStick + kThrowYawOffset;
}

void RibbonGrapple::Update(const animation::Animator& animator, FXMMATRIX playerWorld) noexcept
{
    if (!Available())
    {
        return;
    }
    m_hand.Update(animator, playerWorld);
    XMFLOAT3 hand{};
    XMStoreFloat3(&hand, m_hand.World().r[3]);
    m_handPosition = {hand.x, hand.y, hand.z};
}

math::Vec3 RibbonGrapple::Tip() const noexcept
{
    switch (m_phase)
    {
    case RibbonPhase::Cast:
    {
        const math::Vec3 span = m_target.wrapPoint - m_launch;
        const float length = math::Length(span);
        return length > 1e-4f ? m_launch + span * std::min(1.0f, m_castTravel / length) : m_target.wrapPoint;
    }
    case RibbonPhase::Wrap:
    case RibbonPhase::Pull:
        return m_target.wrapPoint;
    case RibbonPhase::Release:
        // Reels back into her hand.
        return Lerp(m_releaseTip, m_handPosition, Smoothstep(m_phaseSeconds / kUnwindSeconds));
    default:
        return m_handPosition;
    }
}

float RibbonGrapple::CoilAmount() const noexcept
{
    switch (m_phase)
    {
    case RibbonPhase::Wrap:
        return Smoothstep(m_phaseSeconds / Tuning::kWrapSeconds);
    case RibbonPhase::Pull:
        return 1.0f;
    case RibbonPhase::Release:
        return m_wrapped ? 1.0f - Smoothstep(m_phaseSeconds / kUnwindSeconds) : 0.0f;
    default:
        return 0.0f;
    }
}

void RibbonGrapple::AppendDraws(const renderer::SceneRenderer& scene, std::span<const game::StickSpot> sticks,
                                std::vector<renderer::DrawItem>& out) const
{
    using renderer::MeshId;
    if (scene.HasModel(MeshId::Stick))
    {
        for (const game::StickSpot& spot : sticks)
        {
            renderer::DrawItem stick{MeshId::Stick, {}, kWhite};
            XMStoreFloat4x4(&stick.world, XMMatrixTranslation(spot.position.x, spot.position.y, spot.position.z));
            out.push_back(stick);
        }
    }

    const bool ribbonOut = m_phase == RibbonPhase::Cast || m_phase == RibbonPhase::Wrap || m_phase == RibbonPhase::Pull ||
                      m_phase == RibbonPhase::Release;
    if (!ribbonOut)
    {
        return;
    }
    if (scene.HasModel(MeshId::RibbonBand))
    {
        renderer::DrawItem band{MeshId::RibbonBand, {}, kWhite};
        XMStoreFloat4x4(&band.world, BandWorld(m_handPosition, Tip()));
        out.push_back(band);
    }
    const float coil = CoilAmount();
    if (coil > 0.0f && scene.HasModel(MeshId::RibbonCoil))
    {
        // Winds on: from a flat ring to its full height while turning, centred on the wrap point on the axis.
        const math::Vec3& at = m_target.wrapPoint;
        const float spin = (1.0f - coil) * 2.0f * std::numbers::pi_v<float>;
        renderer::DrawItem wound{MeshId::RibbonCoil, {}, kWhite};
        XMStoreFloat4x4(&wound.world, XMMatrixScaling(1.0f, std::max(coil, 0.02f), 1.0f) * XMMatrixRotationY(spin) *
                                          XMMatrixTranslation(m_stick.position.x, at.y, m_stick.position.z));
        out.push_back(wound);
    }
}

} // namespace client::gameplay
