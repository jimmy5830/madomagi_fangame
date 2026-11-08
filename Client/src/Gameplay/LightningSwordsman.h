#pragma once

// Lightning Swordsman (melee). Visual side (to be wired to the renderer):
//   - Procedural zigzag arcs (L-System branching + 3D Perlin noise) expanded to geometry
//     between the targets listed in S2C_ChainLightning.
//   - Dynamic Octree used client-side for predicted chain previews.

#include "Gameplay/PlayerClass.h"

namespace client::gameplay
{

class LightningSwordsman final : public PlayerClass
{
public:
    [[nodiscard]] game::ClassType GetType() const noexcept override
    {
        return game::ClassType::LightningSwordsman;
    }

    [[nodiscard]] std::size_t TryPrimaryAttack(const AttackContext& ctx,
                                               std::span<std::byte> sendBuffer) noexcept override;
};

} // namespace client::gameplay
