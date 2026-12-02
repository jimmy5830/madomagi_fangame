#pragma once

// Ranged enemy bolt (EnemyAttackPattern::Bolt): a yellow ball the Ranged familiar (Monster2) spits at its target
// every attackCooldownTicks. Shared by the server room (authority), the client's offline stand-in (LocalEnemyWorld)
// and the client effect (EnemyBoltEffects), so the ball a player sees is the sphere the room sweeps.
//
//   FSM AttackState ── EnemyEvent::BoltFired (muzzle, direction at the target's chest, per-enemy sequence)
//   EnemyPool        ── flies it in a game::ProjectilePool: straight, constant speed, ends at kMaxRange or the ground
//                       every tick sweeps the step (sphere of kRadius) against the players' capsules; the first one
//                       touched stops it there ── EnemyEvent::BoltHit (player, impact, distance along the path)
//   room             ── S2C_EnemyBoltFire / S2C_EnemyBoltHit; damage only when the archetype's attackDamage > 0
//
// The flight is a pure function of (origin, direction, time), so a client flies the ball itself from the fire packet
// and needs only the hit packet to stop it: a miss costs one packet, not a position stream.
// Not homing: the ball goes where the target stood when it was fired, so moving sideways dodges it.

#include "Common/Game/CombatClass.h"
#include "Common/Math/MathTypes.h"

#include <cmath>

namespace game
{

struct EnemyBoltTuning
{
    static constexpr float kSpeed = 12.0f;    // m/s: from 8 m it takes ~0.65 s, a running player (6 m/s) clears it
    static constexpr float kRadius = 0.3f;    // m: hit sphere, also the drawn core of the ball
    static constexpr float kMaxRange = 20.0f; // m: then it fizzles out (attack range 8 m, dropped past 10 m)
    // Muzzle: the target face on Monster2's body (author_monster1.py BODY_CENTRE / FACE_RINGS, feet pivot).
    static constexpr float kMuzzleForward = 0.45f; // m along the enemy's facing
    static constexpr float kMuzzleHeight = 0.92f;  // m above its feet
    static constexpr float kAimHeight = CharacterBounds::kHeight * 0.5f; // aimed at the middle of the player capsule
};

// Where a bolt leaves an enemy standing at `feet` facing `yaw` (0 = +Z).
[[nodiscard]] inline math::Vec3 BoltMuzzle(const math::Vec3& feet, float yaw) noexcept
{
    return {feet.x + std::sin(yaw) * EnemyBoltTuning::kMuzzleForward, feet.y + EnemyBoltTuning::kMuzzleHeight,
            feet.z + std::cos(yaw) * EnemyBoltTuning::kMuzzleForward};
}

// The point a bolt is aimed at for a player standing at `playerFeet`.
[[nodiscard]] inline math::Vec3 BoltAimPoint(const math::Vec3& playerFeet) noexcept
{
    return playerFeet + math::Vec3{0.0f, EnemyBoltTuning::kAimHeight, 0.0f};
}

} // namespace game
