#pragma once

// The dart gallery: DungeonTest2's gimmick minigame (Maps/DungeonTest2/author_test2.py, the Gallery room), shared by
// Client and Server (same rule as TorchPuzzle: one implementation both sides run).
//
//   Waiting ── a player steps into the gallery's area (TryStart) ──▶ Running: five dartboards fly about the room on
//              fixed sweeps (DartPositionAt, a pure function of the gallery's clock, so every side sees them alike)
//   Running ── a MUSKET ball (CanHitDarts: Mami only; arrows fly through them) strikes a board first on its path ──▶
//              that board breaks (Hit) ── all five broken ──▶ Cleared: the map's gated torches appear
//              (TorchPuzzle::Unlock), the torch rooms beside the hall can be lit
//
// The room is the authority: it starts the run, breaks boards in HandleFireArrow and broadcasts S2C_DartGallery with
// the whole state (a joiner gets it too). Boards are struck where they are when the shot is fired (the musket ball is
// fast, 160 m/s: the room never waits for it). Fixed capacity, no allocation; the broken boards are one bit each.

#include "Common/Collision/Shapes.h"
#include "Common/Game/CombatClass.h"
#include "Common/Game/MapTypes.h"
#include "Common/Math/MathTypes.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace game
{

struct DartTuning
{
    static constexpr std::size_t kCount = 5;
    static constexpr float kBoardRadius = 0.45f; // drawn board (rings, client DungeonProps)
    static constexpr float kBoardThickness = 0.12f;
    static constexpr float kHitRadius = 0.5f; // what a ball must touch: a little more than the board

    // Each board sweeps across the room (in the gallery's frame: x across, depth away from the door, y up):
    //   across = kAmplitude * sin(kSpeed * t + kPhase), y = kHeight + kBob * sin(1.7 * kSpeed * t + kPhase)
    // at its own fixed depth. Slow ones at the back, fast ones near the door.
    static constexpr std::array<float, kCount> kDepth{-1.0f, 0.6f, 2.2f, 3.8f, 5.2f};
    static constexpr std::array<float, kCount> kAmplitude{3.6f, 4.4f, 5.0f, 4.0f, 5.3f};
    static constexpr std::array<float, kCount> kSpeed{1.25f, 0.95f, 0.75f, 1.05f, 0.6f};
    static constexpr std::array<float, kCount> kPhase{0.0f, 1.3f, 2.6f, 3.9f, 5.2f};
    static constexpr std::array<float, kCount> kHeight{1.5f, 2.4f, 1.8f, 2.9f, 2.2f};
    static constexpr std::array<float, kCount> kBob{0.3f, 0.4f, 0.35f, 0.3f, 0.5f};
};

// Only Mami's musket breaks a dartboard.
[[nodiscard]] constexpr bool CanHitDarts(ClassType type) noexcept
{
    return type == ClassType::MusketGunner;
}

// The board's facing (toward the door, the way the shooter looks at it) and its across direction.
[[nodiscard]] math::Vec3 DartFacing(const DartGallerySpot& gallery) noexcept;
// Where dart `index`'s board centre is `seconds` into the run.
[[nodiscard]] math::Vec3 DartPositionAt(const DartGallerySpot& gallery, std::size_t index, float seconds) noexcept;
// The volume a ball must touch to break the board centred at `centre`.
[[nodiscard]] constexpr collision::Capsule DartHitVolume(const math::Vec3& centre) noexcept
{
    return {{centre.x, centre.y - 0.01f, centre.z}, {centre.x, centre.y + 0.01f, centre.z}, DartTuning::kHitRadius};
}
// `feet` stands in the gallery's area (XZ).
[[nodiscard]] constexpr bool InGallery(const DartGallerySpot& gallery, const math::Vec3& feet) noexcept
{
    return feet.x >= gallery.areaMin.x && feet.x <= gallery.areaMax.x && feet.z >= gallery.areaMin.z &&
           feet.z <= gallery.areaMax.z;
}

class DartGallery
{
public:
    enum class State : std::uint8_t
    {
        Absent,  // the map has no gallery
        Waiting, // nobody has come in yet: no boards
        Running, // boards flying
        Cleared, // every board broken: the gimmick is done
    };

    // The map's first gallery (MapDefinition::dartGalleries), waiting; Absent without one.
    void Load(std::span<const DartGallerySpot> galleries) noexcept;

    // Starts the run if it is waiting and `feet` stands in the gallery. Returns true if it started now.
    bool TryStart(const math::Vec3& feet) noexcept;
    // Advances the boards' clock while running.
    void Tick(float dt) noexcept;
    // Breaks board `index`. Returns true if it was whole (false: not running, already broken, no such board).
    // Breaking the last one clears the gallery.
    bool Hit(std::size_t index) noexcept;
    // Adopts the room's state (client): a joiner's sync, or a run seen from outside.
    void Adopt(State state, std::uint8_t hitMask, float seconds) noexcept;

    // The hit volume of every whole board while running, and its board index in `indices` (as long as `out`).
    std::size_t CollectHitVolumes(std::span<collision::Capsule> out, std::span<std::uint8_t> indices) const noexcept;

    [[nodiscard]] State GetState() const noexcept { return m_state; }
    [[nodiscard]] bool Present() const noexcept { return m_state != State::Absent; }
    [[nodiscard]] bool Running() const noexcept { return m_state == State::Running; }
    [[nodiscard]] bool Cleared() const noexcept { return m_state == State::Cleared; }
    [[nodiscard]] const DartGallerySpot& Spot() const noexcept { return m_spot; }
    [[nodiscard]] float Seconds() const noexcept { return m_seconds; }
    [[nodiscard]] std::uint8_t HitMask() const noexcept { return m_hit; }
    [[nodiscard]] bool IsHit(std::size_t index) const noexcept { return index < kCount && (m_hit >> index) & 1u; }
    [[nodiscard]] std::size_t HitCount() const noexcept;
    [[nodiscard]] math::Vec3 Position(std::size_t index) const noexcept
    {
        return DartPositionAt(m_spot, index, m_seconds);
    }

    static constexpr std::size_t kCount = DartTuning::kCount;
    static constexpr std::uint8_t kAllMask = (1u << kCount) - 1u;

private:
    DartGallerySpot m_spot{};
    State m_state = State::Absent;
    float m_seconds = 0.0f;
    std::uint8_t m_hit = 0;
};

} // namespace game
