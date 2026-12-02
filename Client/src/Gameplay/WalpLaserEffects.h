#pragma once

// Walpurgis boss laser effect: plays the replicated laser phase (S2C_EnemyState attackPhase / aimPoint) of every
// enemy whose archetype fires lasers. Presentation only: the pattern, its hit test and the weak point run in the room
// (Common/Game/BossLaser.h), this only shows them, with the same emitter, aim point, beam and weak point radius.
//
//   meshes (WalpLaser.blend, Tools/Soulgem/Assets/fx/author_walp_laser.py), all emissive:
//     None    : a small white orb idles on the skirt rim (LaserCharge, dormant)
//     Charge  : the orb grows from its idle size, spins up ............ ground marker shrinks onto the aim point
//     Lock    : orb throbs white-hot, a thin aim line flickers ......... marker locked at the hit radius, flashing
//     Fire    : pillar bursts out to its radius, spins, and for 3 s ... splash + shard crown where it lands,
//               drags its strike after the player (kFireTrackSpeed),   a spark spray (HitSparkEffects) at the
//               then shrinks away                                      strike, smaller ones while it drags
//     Exposed : the spent orb turns red (LaserWeakPoint) and beats like a heart at the weak point's hit radius;
//               it flickers as the window closes, and an arrow on it makes it flare (OnWeakPointHit)
//
// Each laser keeps its own clock, stepped per rendered frame and re-synced from the replicated phase ticks
// whenever the phase changes, so the animation is smooth at any frame rate and any state-update rate.
// Fixed pool, no allocation after construction.

#include "Common/Math/MathTypes.h"
#include "Gameplay/Enemies/EnemyBase.h"
#include "Gameplay/HitSparkEffects.h"
#include "Renderer/SceneRenderer.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace client::gameplay
{

class WalpLaserEffects
{
public:
    static constexpr std::size_t kMaxLasers = 4; // laser-firing enemies shown at once

    // Follows the enemies' replicated phases; starts a spark spray at the strike point when a beam starts.
    void Update(std::span<const EnemyBase> enemies, float seconds, HitSparkEffects& sparks) noexcept;
    void Clear() noexcept;
    // An arrow struck this enemy's exposed weak point (S2C_ArrowHit::weakPoint): the red orb flares.
    void OnWeakPointHit(std::uint32_t enemyId) noexcept;

    // Mesh parts (each skipped when its WalpLaser*.sgm did not cook) and the aim line beams.
    void AppendDraws(const renderer::SceneRenderer& scene, std::vector<renderer::DrawItem>& out) const;
    void AppendBeams(std::span<renderer::Beam> out, std::size_t& count) const noexcept;

    [[nodiscard]] std::size_t ActiveLasers() const noexcept;

private:
    struct Laser
    {
        bool active = false;
        std::uint32_t enemyId = 0;
        game::EnemyAttackPhase phase = game::EnemyAttackPhase::None;
        float time = 0.0f;       // seconds into the phase
        float totalTime = 0.0f;  // seconds since the boss was first seen (drives spins, so they never jump)
        math::Vec3 emitter{};
        math::Vec3 aim{};        // smoothed toward the replicated aim point
        bool sparked = false;    // this shot's strike spray was spawned
        float burnSpark = 0.0f;  // seconds since the last spray while the beam drags along the ground
        float flash = 0.0f;      // 1 right after a weak point hit, fades to 0
    };

    std::array<Laser, kMaxLasers> m_lasers{};
};

} // namespace client::gameplay
