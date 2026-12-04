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
    MusketGunner = 2,       // ranged: the archer's validated shot (C2S_FireArrow) from a magic musket, no reload
    Count
};

[[nodiscard]] constexpr bool IsValidClass(std::uint8_t value) noexcept
{
    return value < static_cast<std::uint8_t>(ClassType::Count);
}

// Classes whose primary attack is the ranged shot (C2S_FireArrow -> combat::ValidateArrow): same packet, same swept
// path (FrostArcherTuning::kMaxRange / kArrowRadius). The damage (RangedDamage), the cooldown and the presentation
// differ.
[[nodiscard]] constexpr bool IsRangedClass(ClassType type) noexcept
{
    return type == ClassType::FrostArcher || type == ClassType::MusketGunner;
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
    static constexpr std::uint16_t kDamage = 70;            // basic shot on any hit volume
    static constexpr std::uint16_t kWeakPointDamage = 350;  // shot on an exposed weak point (BossLaser.h)
    static constexpr std::uint32_t kCooldownMs = 600; // measured from the release (firing) moment
    static constexpr std::uint32_t kShardsPerImpact = 2048; // GPU frost crystal burst
    static constexpr std::uint32_t kMaxShards = 65536;      // StructuredBuffer capacity (50k+ target)
};

// Mami's musket. The shot itself is the archer's (IsRangedClass): this sets what a ball deals, how often she may fire
// and how fast the ball is drawn. Infinite ammunition: no reload, no magazine.
struct MusketTuning
{
    static constexpr std::uint16_t kDamage = 100;     // basic shot on any hit volume (the bow's: FrostArcherTuning)
    static constexpr std::uint32_t kCooldownMs = 450; // measured from the shot, like the bow's
    static constexpr float kBallSpeed = 160.0f;       // m/s, the predicted ball (presentation; the hit is decided on firing)
};

// The room accepts a ranged shot from this class at most this often (ms).
[[nodiscard]] constexpr std::uint32_t RangedCooldownMs(ClassType type) noexcept
{
    return type == ClassType::MusketGunner ? MusketTuning::kCooldownMs : FrostArcherTuning::kCooldownMs;
}

// What a ranged shot from this class deals: its own basic damage on a body, the shared kWeakPointDamage on an exposed
// weak point (BossLaser.h).
[[nodiscard]] constexpr std::uint16_t RangedDamage(ClassType type, bool weakPoint) noexcept
{
    if (weakPoint)
    {
        return FrostArcherTuning::kWeakPointDamage;
    }
    return type == ClassType::MusketGunner ? MusketTuning::kDamage : FrostArcherTuning::kDamage;
}

struct LightningSwordsmanTuning
{
    // Slash volume in attacker local space (+Z forward), placed in front of the character.
    static constexpr math::Vec3 kSlashHalfExtents{1.2f, 0.6f, 1.0f};
    static constexpr float kSlashForwardOffset = 1.0f;
    static constexpr float kSlashArcHalfAngle = math::kPi / 3.0f; // swing covers yaw +/- 60 deg
    static constexpr std::uint32_t kSlashSweepSteps = 5;           // OBB samples along the arc
    static constexpr std::uint16_t kSlashDamage = 125;
    static constexpr std::uint32_t kCooldownMs = 800;

    static constexpr float kChainRadius = 8.0f;       // octree query radius per jump
    static constexpr std::uint8_t kMaxChainTargets = 5;
    static constexpr float kChainDamageFalloff = 0.7f; // damage multiplier per jump
};

} // namespace game
