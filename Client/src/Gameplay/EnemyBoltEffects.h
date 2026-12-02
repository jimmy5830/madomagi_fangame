#pragma once

// Ranged enemy bolts as the client sees them: the yellow balls Monster2 spits (Common/Game/EnemyBolt.h). The room
// sends only S2C_EnemyBoltFire and, when one lands, S2C_EnemyBoltHit; the flight in between is flown here with the
// same game::ProjectilePool and EnemyBoltTuning the room uses, so it needs no position updates.
//
//   OnFire ── a ball at the muzzle, straight along the packet's direction at kSpeed (stepped per sim tick)
//   OnHit  ── its flight ends at the room's impact distance
//   end    ── a hit ball swells and collapses over ProjectilePool::kHitLingerSeconds; a miss vanishes at its range
//
// Drawn from EnemyBolt.sgm (Tools/Soulgem/Assets/fx/author_enemy_bolt.py, emissive), the core sized to the hit
// sphere and spinning as it flies; without the model, a yellow sphere of the same size. Fixed pool, no allocation.

#include "Common/Game/Projectile.h"
#include "Common/Net/Packets.h"
#include "Renderer/SceneRenderer.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace client::gameplay
{

class EnemyBoltEffects
{
public:
    // Core radius of EnemyBolt.blend at unit scale (its spikes reach 1): the engine scales the core to kRadius.
    static constexpr float kAuthoredCoreRadius = 0.6f;

    void OnFire(const net::S2C_EnemyBoltFire& packet) noexcept;
    void OnHit(const net::S2C_EnemyBoltHit& packet) noexcept;
    // One sim tick (same dt as the room). Call before the tick's packets are applied, as the room moves its bolts
    // before its enemies fire: a ball fired on tick T leaves the muzzle on T + 1 on both sides. Writes each ball
    // that reached its hit this tick to `impacts`; returns how many.
    std::size_t Tick(float dt, std::span<game::ProjectileImpact> impacts) noexcept;
    void Clear() noexcept { m_bolts = game::ProjectilePool{}; }

    void AppendDraws(const renderer::SceneRenderer& scene, float alpha, std::vector<renderer::DrawItem>& out) const;

    [[nodiscard]] std::size_t ActiveCount() const noexcept { return m_bolts.ActiveCount(); }

private:
    game::ProjectilePool m_bolts;
};

} // namespace client::gameplay
