#pragma once

// Class-specific hit registration. The server never trusts client hit claims: it rebuilds each attack volume
// from its own transform and tests it against entity capsules. Shared with the Client so the offline stand-in
// (LocalEnemyWorld) and the server decide hits with the SAME code (docs/archer.md, decision 5).
// All functions write into caller-provided spans -> zero heap allocation per attack.

#include "Common/Collision/Shapes.h"
#include "Common/Game/MapTypes.h"
#include "Common/Math/MathTypes.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

namespace combat
{

struct TargetView
{
    std::uint32_t entityId;
    math::Vec3 position; // feet
    collision::Capsule bounds;
    // Optional second volume an arrow can strike for kWeakPointDamage (the boss's exposed orb, BossLaser.h).
    bool hasWeakPoint = false;
    collision::Capsule weakPoint{};
};

// ----- Frost Archer ---------------------------------------------------------
struct ArrowHit
{
    std::uint32_t targetId;
    float timeOfImpact; // [0, 1] along the max-range path
    math::Vec3 impactPosition;
    bool weakPoint = false; // struck the target's weak point rather than its body
};

// Sweeps the arrow sphere over its full range and returns the EARLIEST hit, body or weak point (a weak point
// struck no later than its body wins).
[[nodiscard]] std::optional<ArrowHit> ValidateArrow(std::uint32_t shooterId, const math::Vec3& shooterFeet,
                                                    const math::Vec3& aimDirection,
                                                    std::span<const TargetView> targets) noexcept;

// A static (non-entity) volume an arrow struck: which one of the span, where along the same max-range path as
// ValidateArrow (so the two can be compared by timeOfImpact), and the point.
struct StaticArrowHit
{
    std::size_t index;
    float timeOfImpact; // [0, 1] along the max-range path
    math::Vec3 impactPosition;
};

// Sweeps the same arrow as ValidateArrow against fixed volumes (the dungeon's torches, game::TorchHitVolume) and
// returns the EARLIEST one struck.
[[nodiscard]] std::optional<StaticArrowHit> ValidateArrowStatic(const math::Vec3& shooterFeet,
                                                                const math::Vec3& aimDirection,
                                                                std::span<const collision::Capsule> volumes) noexcept;

// The first level wall (game::WallBox, MapDefinition::walls) the same arrow strikes, or nothing. Arrows stop at
// walls: whoever validates an arrow drops any enemy or torch hit beyond this one (BeforeWall), so nothing is ever
// struck through stone.
[[nodiscard]] std::optional<StaticArrowHit> ValidateArrowWalls(const math::Vec3& shooterFeet,
                                                               const math::Vec3& aimDirection,
                                                               std::span<const game::WallBox> walls) noexcept;

// A hit at path time `timeOfImpact` happens before the arrow reaches `wall` (always, when no wall is in the way).
[[nodiscard]] constexpr bool BeforeWall(float timeOfImpact, const std::optional<StaticArrowHit>& wall) noexcept
{
    return !wall || timeOfImpact <= wall->timeOfImpact;
}

// ----- Lightning Swordsman --------------------------------------------------
// Samples the swing arc as kSlashSweepSteps OBBs and collects every capsule touched.
// Returns the number of ids written to `outHitIds` (each target reported once).
[[nodiscard]] std::size_t ValidateSlash(std::uint32_t attackerId, const math::Vec3& attackerFeet, float swingYaw,
                                        std::span<const TargetView> targets,
                                        std::span<std::uint32_t> outHitIds) noexcept;

// Greedy nearest-neighbour chain starting at `originTargetId`, up to kMaxChainTargets jumps.
// NOTE: linear scan per jump for now; replaced by the dynamic Octree radius query (O(log N)).
[[nodiscard]] std::size_t ResolveChainLightning(std::uint32_t attackerId, std::uint32_t originTargetId,
                                                std::span<const TargetView> targets,
                                                std::span<std::uint32_t> outChainIds) noexcept;

} // namespace combat
