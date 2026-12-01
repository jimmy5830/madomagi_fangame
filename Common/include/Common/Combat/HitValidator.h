#pragma once

// Class-specific hit registration. The server never trusts client hit claims: it rebuilds each attack volume
// from its own transform and tests it against entity capsules. Shared with the Client so the offline stand-in
// (LocalEnemyWorld) and the server decide hits with the SAME code (docs/archer.md, decision 5).
// All functions write into caller-provided spans -> zero heap allocation per attack.

#include "Common/Collision/Shapes.h"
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
};

// ----- Frost Archer ---------------------------------------------------------
struct ArrowHit
{
    std::uint32_t targetId;
    float timeOfImpact; // [0, 1] along the max-range path
    math::Vec3 impactPosition;
};

// Sweeps the arrow sphere over its full range and returns the EARLIEST capsule hit.
[[nodiscard]] std::optional<ArrowHit> ValidateArrow(std::uint32_t shooterId, const math::Vec3& shooterFeet,
                                                    const math::Vec3& aimDirection,
                                                    std::span<const TargetView> targets) noexcept;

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
