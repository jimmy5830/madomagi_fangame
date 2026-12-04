#pragma once

// Walpurgis boss laser (EnemyAttackPattern::Laser): the pattern's timing, geometry and hit test, shared by the
// server room (authority), the client's offline stand-in (LocalEnemyWorld) and the client effect
// (WalpLaserEffects), so the beam a player sees is exactly the volume the room tests.
//
// Pattern (one shot), run by the FSM's AttackState (EnemyFsm.cpp):
//
//   Charge 1.1 s ── an orb gathers on the skirt rim; the aim point slides after the target at kTrackSpeed
//   Lock   0.45 s ─ aim frozen, the ground marker flashes: run (6 m/s) out of it now, walking (1.31 m/s) is too slow
//   Fire   3 s ──── a pillar from the emitter slants down onto the aim point and, while it burns, the aim point
//                   crawls after the target at kFireTrackSpeed (slower than kTrackSpeed): faster than walking
//                   (1.31 m/s), slower than running (6 m/s), so a player who stops or walks is caught again.
//                   Anyone it touches takes the archetype's attackDamage (30), once per shot
//   Exposed 2 s ─── the spent orb glows red and becomes a weak point: an arrow that strikes it does
//                   FrostArcherTuning::kWeakPointDamage (350) instead of the class damage (RangedDamage). The boss holds still.
//   then attackCooldownTicks of rest, still facing the target, before the next charge.
//
// Between shots the orb idles white on the rim (drawn only); it is a weak point only while Exposed.
//
// Modelled on a hanging jellyfish boss that zaps the floor around the hero from above: the beam always comes from
// high on the boss and strikes the ground where the player stands, so dodging is about leaving the marker.

#include "Common/Collision/Intersect.h"
#include "Common/Game/CombatClass.h"
#include "Common/Game/SimConfig.h"
#include "Common/Math/MathTypes.h"

#include <cmath>
#include <cstdint>

namespace game
{

struct BossLaserTuning
{
    static constexpr std::uint32_t kChargeTicks = kTickRateHz * 11 / 10; // 1.1 s
    static constexpr std::uint32_t kLockTicks = kTickRateHz * 45 / 100;  // 0.45 s
    static constexpr std::uint32_t kFireTicks = kTickRateHz * 3;         // 3 s: the beam burns and tracks
    static constexpr std::uint32_t kExposedTicks = kTickRateHz * 2;      // 2 s weak point window after the beam
    static constexpr float kTrackSpeed = 4.5f; // m/s, Charge: the aim chases the target, but a running player outpaces it
    // m/s, Fire: the live beam drags its ground point after the target. Slow on purpose: above kWalkSpeed (1.31) so
    // walking never escapes it, below kMoveSpeed (6) so running does; a player who stops is caught again.
    static constexpr float kFireTrackSpeed = 2.5f;
    // Emitter: on the rim of the (upside-down) Walpurgis skirt, in front of her. Measured on the cooked model
    // (scale 1.2, hung upside down, hovering 0.4 m): the rim is ~9 m up and ~3.7 m out from the centre.
    static constexpr float kEmitterForward = 3.3f; // m along the boss's facing
    static constexpr float kEmitterHeight = 8.9f;  // m above its feet
    static constexpr float kBeamRadius = 0.7f;     // m: hit radius of the pillar (also its drawn radius)
    static constexpr float kWeakPointRadius = 1.2f; // m: arrow hit sphere of the exposed orb, centred on the emitter
    static constexpr std::uint32_t kMaxVictims = 8; // players one shot can hit (= the room's player cap)
};

// World position the beam leaves from, for a boss standing at `feet` facing `yaw` (0 = +Z).
[[nodiscard]] inline math::Vec3 LaserEmitter(const math::Vec3& feet, float yaw) noexcept
{
    return {feet.x + std::sin(yaw) * BossLaserTuning::kEmitterForward, feet.y + BossLaserTuning::kEmitterHeight,
            feet.z + std::cos(yaw) * BossLaserTuning::kEmitterForward};
}

// The exposed orb an arrow can strike (EnemyAttackPhase::Exposed), as a degenerate capsule so the arrow sweep
// (collision::SweptSphereVsCapsule) treats it like any other hit volume.
[[nodiscard]] inline collision::Capsule LaserWeakPoint(const math::Vec3& feet, float yaw) noexcept
{
    const math::Vec3 centre = LaserEmitter(feet, yaw);
    return {centre, centre, BossLaserTuning::kWeakPointRadius};
}

// The beam's centre line: emitter down to the aim point on the ground.
[[nodiscard]] inline collision::Segment LaserBeam(const math::Vec3& emitter, const math::Vec3& aimPoint) noexcept
{
    return {emitter, {aimPoint.x, 0.0f, aimPoint.z}};
}

// True when the pillar touches a player standing at `playerFeet` (beam capsule vs character capsule).
[[nodiscard]] inline bool LaserHitsPlayer(const math::Vec3& emitter, const math::Vec3& aimPoint,
                                          const math::Vec3& playerFeet) noexcept
{
    const collision::Capsule body = MakeCharacterCapsule(playerFeet);
    const collision::ClosestPoints closest =
        collision::ClosestPointsSegmentSegment(LaserBeam(emitter, aimPoint), {body.a, body.b});
    const float reach = BossLaserTuning::kBeamRadius + body.radius;
    return closest.distanceSq <= reach * reach;
}

} // namespace game
