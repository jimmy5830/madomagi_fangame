#include "Gameplay/WalpLaserEffects.h"

#include "Common/Game/BossLaser.h"
#include "Common/Game/CombatClass.h"
#include "Gameplay/BowRig.h"

#include <DirectXMath.h>

#include <algorithm>
#include <cmath>

namespace client::gameplay
{

using namespace DirectX;
using game::EnemyAttackPhase;
using Tuning = game::BossLaserTuning;

namespace
{

constexpr float kTick = static_cast<float>(game::kTickSeconds);
constexpr float kChargeSeconds = Tuning::kChargeTicks * kTick;
constexpr float kLockSeconds = Tuning::kLockTicks * kTick;
constexpr float kFireSeconds = Tuning::kFireTicks * kTick;
constexpr float kExposedSeconds = Tuning::kExposedTicks * kTick;
// On the ground the pillar hits anyone whose feet are within beam radius + body radius of the aim point: the
// marker's outer rim (radius 1 in WalpLaser.blend) is drawn exactly there.
constexpr float kHitRadius = Tuning::kBeamRadius + game::CharacterBounds::kRadius;

constexpr float kAimFollow = 18.0f;    // 1/s: displayed aim catches up with the replicated one
constexpr float kOrbSize = 1.2f;       // orb scale at full charge (spikes reach ~1.2 m)
constexpr float kIdleOrb = 0.35f;      // idle (dormant) orb as a fraction of kOrbSize; the charge grows from it
constexpr float kWeakPop = 0.15f;      // s: the red orb swells in from the drained white one
constexpr float kWeakClosing = 0.5f;   // s: last part of the window, the red orb flickers (closing soon)
constexpr float kWeakShrink = 0.2f;    // s: at the very end it shrinks back toward the idle size
constexpr float kFlashSeconds = 0.35f; // weak point hit flare
constexpr float kMarkerStart = 2.8f;   // marker starts this many hit radii wide and closes in during the charge
constexpr float kBeamOpen = 0.06f;     // s: the pillar bursts out to full radius
constexpr float kBeamClose = 0.2f;     // s: the last part of Fire, the pillar shrinks away
constexpr float kImpactPop = 0.09f;    // s: the splash pops up as the beam lands
constexpr float kBurnSparkEvery = 0.3f; // s: while the beam burns, a smaller spark spray where it drags along
constexpr float kBurnSparkScale = 1.2f;
constexpr float kBeamSpin = 9.0f;      // rad/s about its own axis
constexpr float kImpactSize = 1.35f;   // splash radius in hit radii
constexpr float kSparkScale = 2.5f;    // spark spray at the strike (HitSparkEffects scale)
constexpr float kHotTint = 1.8f;       // > 1 saturates the emissive color toward white
constexpr XMFLOAT4 kWhiteBlue{0xE6 / 255.0f, 0xF7 / 255.0f, 1.0f, 1.0f}; // #E6F7FF, as in author_walp_laser.py

[[nodiscard]] float PhaseSeconds(EnemyAttackPhase phase) noexcept
{
    switch (phase)
    {
    case EnemyAttackPhase::Charge:
        return kChargeSeconds;
    case EnemyAttackPhase::Lock:
        return kLockSeconds;
    case EnemyAttackPhase::Fire:
        return kFireSeconds;
    case EnemyAttackPhase::Exposed:
        return kExposedSeconds;
    default:
        return 0.0f;
    }
}

[[nodiscard]] float EaseOutCubic(float t) noexcept
{
    t = std::clamp(t, 0.0f, 1.0f);
    const float u = 1.0f - t;
    return 1.0f - u * u * u;
}

[[nodiscard]] XMFLOAT4 Tint(float k) noexcept
{
    return {k, k, k, 1.0f};
}

void PushOrb(renderer::MeshId mesh, const math::Vec3& at, float size, float spin, XMFLOAT4 tint,
             std::vector<renderer::DrawItem>& out)
{
    renderer::DrawItem item{mesh, {}, tint};
    XMStoreFloat4x4(&item.world, XMMatrixScaling(size, size, size) * XMMatrixRotationX(1.3f * spin) *
                                     XMMatrixRotationY(3.0f * spin) * XMMatrixTranslation(at.x, at.y, at.z));
    out.push_back(item);
}

[[nodiscard]] math::Vec3 Ground(const math::Vec3& p) noexcept
{
    return {p.x, 0.0f, p.z};
}

// 1 while the beam burns, falling to 0 over the last kBeamClose seconds of Fire (`time` = seconds into Fire).
[[nodiscard]] float BeamSink(float time) noexcept
{
    return std::clamp((kFireSeconds - time) / kBeamClose, 0.0f, 1.0f);
}

// Pillar radius over the Fire phase: bursts out (overshooting a little), hums while it burns, then shrinks to
// nothing at the very end. Timed in seconds so a longer beam only lengthens the hum.
[[nodiscard]] float BeamRadius(float time, float totalTime) noexcept
{
    if (time < kBeamOpen)
    {
        return Tuning::kBeamRadius * 1.25f * EaseOutCubic(time / kBeamOpen);
    }
    const float settle = std::clamp((time - kBeamOpen) / 0.06f, 0.0f, 1.0f); // 1.25x -> 1x
    return Tuning::kBeamRadius * (1.25f - 0.25f * settle) * (1.0f + 0.06f * std::sin(40.0f * totalTime)) *
           BeamSink(time);
}

void PushGroundPiece(renderer::MeshId mesh, const math::Vec3& at, float radius, float spin, XMFLOAT4 tint,
                     std::vector<renderer::DrawItem>& out)
{
    renderer::DrawItem item{mesh, {}, tint};
    XMStoreFloat4x4(&item.world, XMMatrixScaling(radius, radius, radius) * XMMatrixRotationY(spin) *
                                     XMMatrixTranslation(at.x, 0.0f, at.z));
    out.push_back(item);
}

} // namespace

void WalpLaserEffects::Update(std::span<const EnemyBase> enemies, float seconds, HitSparkEffects& sparks) noexcept
{
    const float dt = std::clamp(seconds, 0.0f, 0.1f);
    std::array<bool, kMaxLasers> seen{};
    for (const EnemyBase& enemy : enemies)
    {
        const EnemyAttackPhase phase = enemy.AttackPhase();
        if (enemy.Archetype().attackPattern != game::EnemyAttackPattern::Laser)
        {
            continue; // every laser boss is tracked, between shots too: its orb idles on the rim
        }
        auto slot = std::ranges::find_if(m_lasers, [&](const Laser& l) { return l.active && l.enemyId == enemy.Id(); });
        const bool fresh = slot == m_lasers.end();
        if (fresh)
        {
            slot = std::ranges::find(m_lasers, false, &Laser::active);
            if (slot == m_lasers.end())
            {
                continue; // more lasers than the pool shows
            }
        }
        Laser& laser = *slot;
        seen[static_cast<std::size_t>(slot - m_lasers.begin())] = true;
        const float synced = std::min(enemy.AttackPhaseTicks() * kTick, PhaseSeconds(phase));
        if (fresh)
        {
            laser = {true, enemy.Id(), phase, synced, synced, {}, enemy.AimPoint(), false, 0.0f, 0.0f};
        }
        else if (phase != laser.phase)
        {
            laser.phase = phase;
            laser.time = synced;
        }
        else
        {
            laser.time = phase == EnemyAttackPhase::None ? laser.time + dt
                                                         : std::min(laser.time + dt, PhaseSeconds(phase));
        }
        laser.totalTime += dt;
        laser.flash = std::max(0.0f, laser.flash - dt / kFlashSeconds);
        laser.emitter = game::LaserEmitter(enemy.Position(), enemy.Yaw());
        if (phase == EnemyAttackPhase::Charge || phase == EnemyAttackPhase::Fire)
        {
            // Tracking (the charge's marker, the live beam's strike): glide between replicated aim points.
            laser.aim += (enemy.AimPoint() - laser.aim) * std::min(1.0f, kAimFollow * dt);
        }
        else
        {
            laser.aim = enemy.AimPoint(); // locked: show exactly where the room tests the beam
        }
        // The beam just came out: one spark spray where it strikes (not when joining a beam half-way through),
        // then smaller sprays every kBurnSparkEvery while it drags across the ground.
        if (phase != EnemyAttackPhase::Fire)
        {
            laser.sparked = false;
            laser.burnSpark = 0.0f;
        }
        else
        {
            const math::Vec3 strike = Ground(laser.aim);
            if (!laser.sparked)
            {
                laser.sparked = true;
                if (laser.time < 0.2f)
                {
                    sparks.Spawn(strike + math::Vec3{0.0f, 0.15f, 0.0f}, strike - laser.emitter, kSparkScale);
                }
            }
            else if ((laser.burnSpark += dt) >= kBurnSparkEvery && laser.time < kFireSeconds - kBeamClose)
            {
                laser.burnSpark = 0.0f;
                sparks.Spawn(strike + math::Vec3{0.0f, 0.15f, 0.0f}, strike - laser.emitter, kBurnSparkScale);
            }
        }
    }
    for (std::size_t i = 0; i < kMaxLasers; ++i)
    {
        if (!seen[i])
        {
            m_lasers[i].active = false; // the boss died / despawned
        }
    }
}

void WalpLaserEffects::Clear() noexcept
{
    for (Laser& laser : m_lasers)
    {
        laser.active = false;
    }
}

void WalpLaserEffects::OnWeakPointHit(std::uint32_t enemyId) noexcept
{
    const auto it = std::ranges::find_if(m_lasers, [&](const Laser& l) { return l.active && l.enemyId == enemyId; });
    if (it != m_lasers.end())
    {
        it->flash = 1.0f;
    }
}

std::size_t WalpLaserEffects::ActiveLasers() const noexcept
{
    return static_cast<std::size_t>(std::ranges::count(m_lasers, true, &Laser::active));
}

void WalpLaserEffects::AppendDraws(const renderer::SceneRenderer& scene, std::vector<renderer::DrawItem>& out) const
{
    using renderer::MeshId;
    for (const Laser& laser : m_lasers)
    {
        if (!laser.active)
        {
            continue;
        }
        const float phaseSeconds = PhaseSeconds(laser.phase);
        const float u = phaseSeconds > 0.0f ? std::clamp(laser.time / phaseSeconds, 0.0f, 1.0f) : 1.0f;
        const float t = laser.totalTime;

        // Exposed: the spent orb is the weak point, red, at the room's hit radius. It swells in, beats, flickers as
        // the window closes, shrinks back at the very end, and flares when an arrow strikes it.
        if (laser.phase == EnemyAttackPhase::Exposed)
        {
            const float left = kExposedSeconds - laser.time;
            const float pop = 0.5f + 0.5f * EaseOutCubic(laser.time / kWeakPop);
            const float beat = std::pow(std::max(0.0f, std::sin(7.0f * t)), 6.0f); // sharp heartbeat
            const float shrink = left < kWeakShrink ? std::max(kIdleOrb, left / kWeakShrink) : 1.0f;
            const float size = Tuning::kWeakPointRadius * pop * shrink * (1.0f + 0.08f * beat + 0.35f * laser.flash);
            const bool closing = left < kWeakClosing && std::fmod(laser.time * 14.0f, 1.0f) < 0.35f;
            const float glow = (closing ? 0.55f : 1.0f + 0.35f * beat) + 1.2f * laser.flash;
            if (scene.HasModel(MeshId::WalpLaserWeakPoint))
            {
                PushOrb(MeshId::WalpLaserWeakPoint, laser.emitter, size, 0.5f * t, Tint(glow), out);
            }
            else if (scene.HasModel(MeshId::WalpLaserCharge)) // no red mesh cooked: tint the white orb red
            {
                PushOrb(MeshId::WalpLaserCharge, laser.emitter, size, 0.5f * t, {1.6f * glow, 0.15f, 0.1f, 1.0f}, out);
            }
            continue;
        }

        // Orb on the skirt rim: idles small, gathers during Charge, throbs white-hot on Lock, drains while the beam
        // fires.
        float orb = 0.0f;
        float orbTint = 1.0f;
        switch (laser.phase)
        {
        case EnemyAttackPhase::None:
            orb = kOrbSize * kIdleOrb * (1.0f + 0.06f * std::sin(3.0f * t));
            break;
        case EnemyAttackPhase::Charge:
            orb = kOrbSize * (kIdleOrb + (1.0f - kIdleOrb) * EaseOutCubic(u)) * (1.0f + 0.08f * std::sin(28.0f * t));
            orbTint = 1.0f + 0.4f * u;
            break;
        case EnemyAttackPhase::Lock:
            orb = kOrbSize * (1.0f + 0.14f * std::sin(55.0f * t));
            orbTint = kHotTint;
            break;
        case EnemyAttackPhase::Fire:
            orb = kOrbSize * (1.0f - 0.6f * u);
            orbTint = kHotTint - 0.6f * u;
            break;
        default:
            break;
        }
        if (scene.HasModel(MeshId::WalpLaserCharge) && orb > 0.0f)
        {
            // Idle: a slow drift; charging and after: the fast spin the beam was authored with.
            const float spin = laser.phase == EnemyAttackPhase::None ? 0.3f * t : t;
            PushOrb(MeshId::WalpLaserCharge, laser.emitter, orb, spin, Tint(orbTint), out);
        }

        // Ground telegraph: closes in on the aim point while charging, then flashes once locked.
        if (scene.HasModel(MeshId::WalpLaserMarker) &&
            (laser.phase == EnemyAttackPhase::Charge || laser.phase == EnemyAttackPhase::Lock))
        {
            const bool locked = laser.phase == EnemyAttackPhase::Lock;
            const float radius = locked ? kHitRadius : kHitRadius * (kMarkerStart - (kMarkerStart - 1.0f) * EaseOutCubic(u));
            const float tint = locked ? (std::fmod(laser.time * 10.0f, 1.0f) < 0.5f ? kHotTint : 1.0f) : 1.0f;
            PushGroundPiece(MeshId::WalpLaserMarker, laser.aim, radius, (locked ? 6.0f : 1.6f) * t, Tint(tint), out);
        }

        if (laser.phase != EnemyAttackPhase::Fire)
        {
            continue;
        }
        // The pillar: emitter down to the ground point, spinning about its own axis.
        const math::Vec3 strike = Ground(laser.aim);
        const math::Vec3 path = strike - laser.emitter;
        const float length = math::Length(path);
        const float radius = BeamRadius(laser.time, t);
        const float hot = laser.time < kBeamOpen * 1.5f ? kHotTint : 1.0f;
        if (scene.HasModel(MeshId::WalpLaserBeam) && radius > 0.0f && length > 0.01f)
        {
            renderer::DrawItem item{MeshId::WalpLaserBeam, {}, Tint(hot)};
            XMStoreFloat4x4(&item.world,
                            XMMatrixScaling(radius, radius, length) * XMMatrixRotationZ(kBeamSpin * t) *
                                ArrowWorld(XMVectorSet(laser.emitter.x, laser.emitter.y, laser.emitter.z, 1.0f),
                                           XMVectorSet(path.x, path.y, path.z, 0.0f)));
            out.push_back(item);
        }
        // Splash + shard crown: pops up as the beam lands, holds while it burns, sinks with it.
        if (scene.HasModel(MeshId::WalpLaserImpact))
        {
            const float pop = EaseOutCubic(laser.time / kImpactPop);
            const float sink = BeamSink(laser.time);
            const float size = kHitRadius * kImpactSize * (0.5f + 0.5f * pop) * sink * (1.0f + 0.05f * std::sin(33.0f * t));
            if (size > 0.0f)
            {
                PushGroundPiece(MeshId::WalpLaserImpact, strike, size, -2.5f * t, Tint(hot), out);
            }
        }
    }
}

void WalpLaserEffects::AppendBeams(std::span<renderer::Beam> out, std::size_t& count) const noexcept
{
    // Lock: a thin flickering aim line from the orb to the marker, the last warning before the pillar.
    for (const Laser& laser : m_lasers)
    {
        if (!laser.active || laser.phase != EnemyAttackPhase::Lock || count >= out.size())
        {
            continue;
        }
        const math::Vec3 strike = Ground(laser.aim);
        renderer::Beam beam{};
        beam.a = {laser.emitter.x, laser.emitter.y, laser.emitter.z};
        beam.b = {strike.x, strike.y, strike.z};
        beam.radius = 0.03f + 0.02f * std::fabs(std::sin(45.0f * laser.totalTime));
        beam.color = kWhiteBlue;
        beam.emissive = 1.0f;
        out[count++] = beam;
    }
}

} // namespace client::gameplay
