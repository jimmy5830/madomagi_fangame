#pragma once

// Arrow impact effect: a blue spark burst where an arrow's validated hit lands, on regular enemies and on the
// Walpurgis boss alike. Presentation only; it decides nothing about hits.
//
//   meshes  (HitSpark.blend, Tools/Soulgem/Assets/fx/author_hit_spark.py), all emissive, oriented along the flight:
//     core  : star crystal flash       pops to full size in 30 ms, gone at 150 ms
//     burst : needles sprayed back     shoot out (ease-out) to 1.2x, spin, collapse by 300 ms
//     ring  : shock ring round the axis expands 0.5x -> 2.8x by 280 ms, thinning along the axis
//   streaks (beams): sparks thrown back out of the surface with gravity and drag, 0.22-0.45 s each, drawn as
//     velocity-stretched streaks that thin out with age.
//
// Fixed pools, no allocation after construction; when every burst slot is busy the oldest one is reused.
// Stepped per rendered frame (like the bow string spring), not per sim tick.

#include "Common/Game/EnemyArchetype.h"
#include "Common/Math/MathTypes.h"
#include "Renderer/SceneRenderer.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace client::gameplay
{

class HitSparkEffects
{
public:
    static constexpr std::size_t kMaxBursts = 16;
    static constexpr std::size_t kStreaksPerBurst = 32; // the most a burst throws (the boss's)
    static constexpr std::size_t kMaxStreaks = kMaxBursts * kStreaksPerBurst;
    static constexpr float kBurstSeconds = 0.5f; // the slot is free again after this (the longest streak is done)

    // `flightDirection` is the arrow's (unit or not); the burst sprays back against it. `scale` 1 = regular enemy.
    void Spawn(const math::Vec3& impact, const math::Vec3& flightDirection, float scale) noexcept;
    void Update(float seconds) noexcept;
    void Clear() noexcept;

    // Mesh parts (skipped when HitSpark*.sgm did not cook) and streak beams of every live burst.
    void AppendDraws(const renderer::SceneRenderer& scene, std::vector<renderer::DrawItem>& out) const;
    void AppendBeams(std::span<renderer::Beam> out, std::size_t& count) const noexcept;

    [[nodiscard]] std::size_t ActiveBursts() const noexcept;

private:
    struct Streak
    {
        math::Vec3 position{};
        math::Vec3 velocity{};
        float life = 0.0f; // seconds it lives
        bool hot = false;  // white-hot or electric blue
    };
    struct Burst
    {
        bool active = false;
        float age = 0.0f;
        float scale = 1.0f;
        float roll = 0.0f; // random spin about the flight axis, so repeated hits do not look stamped
        math::Vec3 position{};
        math::Vec3 direction{}; // unit flight direction
        std::uint32_t streakCount = 0;
        std::array<Streak, kStreaksPerBurst> streaks{};
    };

    [[nodiscard]] float Random01() noexcept;

    std::array<Burst, kMaxBursts> m_bursts{};
    std::uint32_t m_rng = 0x9E3779B9u;
};

// Effect scale for an arrow hit on this kind of enemy: 1 for the regular ones, larger with the hit capsule, up to
// 3x for the Walpurgis boss (a 10 m witch would swallow a regular-sized spark).
[[nodiscard]] float HitSparkScale(game::EnemyArchetypeId archetype) noexcept;

} // namespace client::gameplay
