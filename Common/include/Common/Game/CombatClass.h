#pragma once

// Class definitions and gameplay tuning shared by Client and Server.
// Both sides MUST read the same constants, otherwise prediction and validation diverge.

#include "Common/Collision/Shapes.h"
#include "Common/Math/MathTypes.h"

#include <cstdint>

namespace game
{

enum class ClassType : std::uint8_t
{
    FrostArcher = 0,        // ranged: projectile sweep, GPU compute frost shards
    LightningSwordsman = 1, // melee: OBB slash sweep, octree chain lightning
    Count
};

[[nodiscard]] constexpr bool IsValidClass(std::uint8_t value) noexcept
{
    return value < static_cast<std::uint8_t>(ClassType::Count);
}

// Entity hit volume: vertical capsule from feet to head.
struct CharacterBounds
{
    static constexpr float kRadius = 0.4f;
    static constexpr float kHeight = 1.8f;      // total height incl. hemispheres
    static constexpr float kAttackHeight = 1.3f; // arrow muzzle / sword center above the feet
};

// Player health, identical for every class: the room owns it, clients only show it (S2C_PlayerHit).
struct PlayerTuning
{
    static constexpr std::uint16_t kMaxHp = 100; // a player joins (and enters a map) with this much
};

[[nodiscard]] constexpr collision::Capsule MakeCharacterCapsule(const math::Vec3& feet) noexcept
{
    return {feet + math::Vec3{0.0f, CharacterBounds::kRadius, 0.0f},
            feet + math::Vec3{0.0f, CharacterBounds::kHeight - CharacterBounds::kRadius, 0.0f},
            CharacterBounds::kRadius};
}

struct FrostArcherTuning
{
    static constexpr float kArrowSpeed = 60.0f;  // m/s
    static constexpr float kArrowRadius = 0.1f;  // swept sphere radius
    static constexpr float kMaxRange = 80.0f;    // m
    static constexpr std::uint16_t kDamage = 50;            // basic shot on any hit volume
    static constexpr std::uint16_t kWeakPointDamage = 100;  // shot on an exposed weak point (BossLaser.h)
    static constexpr std::uint32_t kCooldownMs = 600; // measured from the release (firing) moment
    static constexpr std::uint32_t kShardsPerImpact = 2048; // GPU frost crystal burst
    static constexpr std::uint32_t kMaxShards = 65536;      // StructuredBuffer capacity (50k+ target)
};

struct LightningSwordsmanTuning
{
    // Slash volume in attacker local space (+Z forward), placed in front of the character.
    static constexpr math::Vec3 kSlashHalfExtents{1.2f, 0.6f, 1.0f};
    static constexpr float kSlashForwardOffset = 1.0f;
    static constexpr float kSlashArcHalfAngle = math::kPi / 3.0f; // swing covers yaw +/- 60 deg
    static constexpr std::uint32_t kSlashSweepSteps = 5;           // OBB samples along the arc
    static constexpr std::uint16_t kSlashDamage = 50;
    static constexpr std::uint32_t kCooldownMs = 800;

    static constexpr float kChainRadius = 8.0f;       // octree query radius per jump
    static constexpr std::uint8_t kMaxChainTargets = 5;
    static constexpr float kChainDamageFalloff = 0.7f; // damage multiplier per jump
};

} // namespace game
