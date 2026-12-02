#pragma once

// Arrow flight for the Frost Archer (docs/archer.md section 6).
//
//   Fire ──▶ straight flight at constant speed (no gravity, decision 2) ──▶ end of path
//                                                                           ├─ Hit    : stuck at the impact, lingers
//                                                                           ├─ Range  : kMaxRange reached, removed
//                                                                           └─ Ground : y = 0 reached, removed
//
// The path's end is known up front (range or ground), and a hit can only shorten it (SetImpact). The flight is
// therefore a pure function of (origin, direction, speed, time), which keeps it deterministic and testable.
// Fixed pool, no heap allocation per shot, same rule as game::enemy::EnemyPool. When every slot is in flight a new
// shot is refused (archer.md section 10).

#include "Common/Math/MathTypes.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace game
{

enum class ProjectileEnd : std::uint8_t
{
    Range,  // flew its full range
    Ground, // reached the ground plane y = 0
    Hit,    // stopped at a validated impact (server S2C_ArrowHit, or the offline stand-in)
};

struct Projectile
{
    bool active = false;
    std::uint32_t ownerId = 0;  // shooter entity id
    std::uint32_t sequence = 0; // shooter's input sequence (C2S_FireArrow::inputSeq): matches the hit packet
    math::Vec3 origin{};
    math::Vec3 direction{}; // unit
    float speed = 0.0f;     // m/s
    float travelled = 0.0f; // m along `direction`
    float endDistance = 0.0f;
    ProjectileEnd end = ProjectileEnd::Range; // what happens when `travelled` reaches `endDistance`
    bool stopped = false;                     // reached the end; only a Hit stays visible (lingers)
    float lingerSeconds = 0.0f;
    math::Vec3 position{};
    math::Vec3 previousPosition{}; // position one tick ago, for render interpolation
};

// An arrow whose flight ended at its validated hit during one Tick: where it struck and which way it flew.
// Presentation hooks on this moment (the client's hit spark), not on the hit packet, so the effect plays when the
// arrow visibly arrives rather than when the hit was decided.
struct ProjectileImpact
{
    std::uint32_t ownerId = 0;
    std::uint32_t sequence = 0;
    math::Vec3 position{};
    math::Vec3 direction{}; // unit, the flight direction
};

// Distance along `direction` (unit) from `origin` to the ground plane y = 0. A shot that never descends, or starts
// below the ground, returns `maxDistance`.
[[nodiscard]] float DistanceToGround(const math::Vec3& origin, const math::Vec3& direction, float maxDistance) noexcept;

class ProjectilePool
{
public:
    static constexpr std::size_t kCapacity = 32;
    static constexpr float kHitLingerSeconds = 0.25f; // a hit arrow stays stuck at the impact this long

    // Starts a straight flight. `direction` is normalized here; a zero vector is refused. Returns nullptr when the
    // pool is full or the direction is invalid.
    Projectile* Fire(std::uint32_t ownerId, std::uint32_t sequence, const math::Vec3& origin,
                     const math::Vec3& direction, float speed, float maxRange) noexcept;

    // Ends the flight of (ownerId, sequence) with a hit at `distance` along its path. Only shortens the path: an
    // impact beyond the current end (or for an unknown shot) is ignored. Returns true if the end changed.
    bool SetImpact(std::uint32_t ownerId, std::uint32_t sequence, float distance) noexcept;

    // Advances every flight by `dt` seconds.
    void Tick(float dt) noexcept { (void)Tick(dt, {}); }
    // Same, and writes each flight that ended at a Hit on this tick to `impacts` (those past its size are not
    // reported). Returns how many were written.
    std::size_t Tick(float dt, std::span<ProjectileImpact> impacts) noexcept;

    [[nodiscard]] Projectile* Find(std::uint32_t ownerId, std::uint32_t sequence) noexcept;
    [[nodiscard]] std::span<const Projectile> Slots() const noexcept { return m_slots; }
    [[nodiscard]] std::size_t ActiveCount() const noexcept;

private:
    std::array<Projectile, kCapacity> m_slots{};
};

} // namespace game
