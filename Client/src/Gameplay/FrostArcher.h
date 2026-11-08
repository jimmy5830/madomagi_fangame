#pragma once

// Frost Archer (ranged). Visual side (to be wired to the renderer):
//   - FrostParticleCS.hlsl simulates up to FrostArcherTuning::kMaxShards crystal shards
//     in a RWStructuredBuffer, drawn via ExecuteIndirect.
//   - S2C_ArrowHit.impactPosition seeds a kShardsPerImpact burst.

#include "Gameplay/PlayerClass.h"

namespace client::gameplay
{

class FrostArcher final : public PlayerClass
{
public:
    [[nodiscard]] game::ClassType GetType() const noexcept override { return game::ClassType::FrostArcher; }

    [[nodiscard]] std::size_t TryPrimaryAttack(const AttackContext& ctx,
                                               std::span<std::byte> sendBuffer) noexcept override;
};

} // namespace client::gameplay
