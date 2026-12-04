#pragma once

// Dungeon torch puzzle, shared by Client and Server (same rule as EnemyPool: one implementation both sides run).
//
//   map load ──▶ every torch of the map's table (MapDefinition::torches) cold
//   arrow    ──▶ (frost arrows only: CanLightTorches) HitValidator ValidateArrowStatic against TorchHitVolume(spot) ──▶ the first torch on the path is lit
//                (only when no enemy is struck earlier on the same path: whatever the arrow meets first stops it)
//   all lit  ──▶ Solved(): the map's exit stair unseals (MapDefinition::stairs), its exit gate opens (exitGates)
//
// Gated torches (TorchSpot::gated, DungeonTest2's West / East) are not there until Unlock() (the map's dart gallery
// cleared, DartGallery.h): no hit volume, cannot be lit, not drawn. Solved() still wants every torch of the table, so
// the gimmick has to be cleared before the puzzle can be.
//
// The room is the authority: it lights torches in HandleFireArrow and broadcasts S2C_TorchLit with the whole lit
// mask, so a late joiner (or a lost packet) converges on the next one. Lit torches stay lit until the map reloads.
// Fixed capacity, no allocation; the lit state is one bit per torch.

#include "Common/Collision/Shapes.h"
#include "Common/Game/CombatClass.h"
#include "Common/Game/MapTypes.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace game
{

// Torch.blend dimensions (Tools/Soulgem/Assets/dungeon/author_torch.py, the "= TorchTuning" numbers there).
struct TorchTuning
{
    static constexpr float kStandHeight = 1.46f;     // top of the bowl rim: the stand's collision box height
    static constexpr float kFootprintHalf = 0.35f;   // half width of the plinth: the stand's collision box
    static constexpr float kFlameBaseHeight = 1.30f; // coal bed: TorchFlame.sgm's origin sits here
    // Arrow target: the bowl, the flame above it and the top of the column. Generous on purpose (the archer aims
    // at a 0.9 m bowl from across a room).
    static constexpr float kHitBottom = 0.85f;
    static constexpr float kHitTop = 2.10f;
    static constexpr float kHitRadius = 0.45f;
};

// Only the archer's frost arrow lights a frost torch. Any other shot (Mami's musket ball) flies through the torches,
// as arrows fly through dartboards (CanHitDarts): each gimmick belongs to one character.
[[nodiscard]] constexpr bool CanLightTorches(ClassType type) noexcept
{
    return type == ClassType::FrostArcher;
}

// The volume an arrow must touch to light the torch at `spot`.
[[nodiscard]] constexpr collision::Capsule TorchHitVolume(const TorchSpot& spot) noexcept
{
    return {{spot.position.x, spot.position.y + TorchTuning::kHitBottom, spot.position.z},
            {spot.position.x, spot.position.y + TorchTuning::kHitTop, spot.position.z},
            TorchTuning::kHitRadius};
}

// Where a lit torch's flame burns (its base): sparks and the ignition flare start here.
[[nodiscard]] constexpr math::Vec3 TorchFlamePosition(const TorchSpot& spot) noexcept
{
    return {spot.position.x, spot.position.y + TorchTuning::kFlameBaseHeight, spot.position.z};
}

class TorchPuzzle
{
public:
    static constexpr std::size_t kMaxTorches = 8; // the lit mask is one byte

    // Places the map's torches, all cold, the gated ones absent. Entries past kMaxTorches are ignored (CommonTests
    // keeps the tables under).
    void Load(std::span<const TorchSpot> torches) noexcept;

    // The gimmick is cleared: the gated torches appear (cold). Returns true the first time.
    bool Unlock() noexcept;
    [[nodiscard]] bool Unlocked() const noexcept { return m_unlocked; }
    [[nodiscard]] bool HasGated() const noexcept { return m_gated != 0; }

    // Lights torch `index`. Returns true if it was cold (false: already lit, absent, or no such torch).
    bool Light(std::size_t index) noexcept;
    // Adopts the room's lit mask (client): bits past the torch count, and of absent torches, are dropped.
    void SetLitMask(std::uint8_t mask) noexcept;

    // The hit volume of every torch that is there (not an absent gated one), in table order, for ValidateArrowStatic,
    // and (if `indices` is given, as long as `out`) each one's torch index: ValidateArrowStatic's hit index is an index
    // into `out`, so map it through `indices`. Returns the number written.
    std::size_t CollectHitVolumes(std::span<collision::Capsule> out, std::span<std::uint8_t> indices = {}) const noexcept;

    [[nodiscard]] std::size_t TorchCount() const noexcept { return m_count; }
    [[nodiscard]] const TorchSpot& Spot(std::size_t index) const noexcept { return m_spots[index]; }
    [[nodiscard]] bool IsLit(std::size_t index) const noexcept { return index < m_count && (m_lit >> index) & 1u; }
    // Torch `index` stands (not gated, or the gimmick is cleared).
    [[nodiscard]] bool IsPresent(std::size_t index) const noexcept
    {
        return index < m_count && (m_unlocked || ((m_gated >> index) & 1u) == 0);
    }
    [[nodiscard]] std::uint8_t LitMask() const noexcept { return m_lit; }
    [[nodiscard]] std::size_t LitCount() const noexcept;
    // True once every torch burns. A map without torches has nothing to solve (false): its stair, if any, stays shut.
    [[nodiscard]] bool Solved() const noexcept { return m_count > 0 && m_lit == AllMask(); }

private:
    [[nodiscard]] std::uint8_t AllMask() const noexcept
    {
        return static_cast<std::uint8_t>((1u << m_count) - 1u);
    }

    std::array<TorchSpot, kMaxTorches> m_spots{};
    std::size_t m_count = 0;
    std::uint8_t m_lit = 0;
    std::uint8_t m_gated = 0; // bit i = torch i waits for Unlock()
    bool m_unlocked = false;
};

// True if `feet` stands on the stair's exit pad (XZ plane; any height up to the pad box's top).
[[nodiscard]] constexpr bool OnExitPad(const StairSpot& stair, const math::Vec3& feet) noexcept
{
    return feet.x >= stair.padMin.x && feet.x <= stair.padMax.x && feet.z >= stair.padMin.z &&
           feet.z <= stair.padMax.z && feet.y <= stair.padMax.y;
}

} // namespace game
