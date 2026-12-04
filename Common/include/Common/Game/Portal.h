#pragma once

// The dimension gate (차원문, Tools/Soulgem/Assets/dungeon/author_portal.py, Portal.blend) as game data:
//
//   - where it stands on a map (PortalSpot, MapDefinition::portals): the arrival gate at a map's player spawn;
//   - its solid pillars (PortalPillars), so players walk through the opening and not through the stone;
//   - the walk out of it (EvaluatePortalArrival): from inside the veil, forward to the spawn, as the picture fades in
//     after a map change (client MapTransitionCutscene);
//   - where it stands on the dungeon's exit stair (StairPortalOffset): the same door, on the landing;
//   - as an exit (ExitGateSpot, MapDefinition::exitGates; DungeonTest2's upper floor): open once the torch puzzle is
//     solved, stepping into its veil (InExitGate) starts the walk through it (EvaluateGateEntry) into the next map.
//
// Pure functions of their inputs, deterministic like StairClimb.h, so a room could move a player along them too.

#include "Common/Game/MapTypes.h"
#include "Common/Game/SimConfig.h"
#include "Common/Game/StairClimb.h"
#include "Common/Math/MathTypes.h"

#include <array>

namespace game
{

struct PortalTuning
{
    // author_portal.py, gate space (x across, z through the opening, y up; origin mid-threshold on the floor).
    static constexpr float kOpeningHalf = 1.1f;
    static constexpr float kPillarOuter = 1.5f;
    static constexpr float kDepthHalf = 0.225f;
    static constexpr float kOpeningHeight = 1.9f;
    static constexpr float kLintelTop = 2.25f;
    // Arrival: she starts inside the veil (hidden by it) and walks out along +z to kArrivalEnd, the map's spawn. Far
    // enough that the default orbit camera behind her (8 m back, 0.35 rad down) looks over the lintel, not into it.
    static constexpr float kArrivalStart = -0.3f;
    static constexpr float kArrivalEnd = 5.0f;
    static constexpr float kArrivalSpeed = MovementTuning::kWalkSpeed; // M_Walk's own speed: no foot sliding
    [[nodiscard]] static constexpr float ArrivalSeconds() noexcept
    {
        return (kArrivalEnd - kArrivalStart) / kArrivalSpeed;
    }
};

// The gate on top of the exit stair, in stair space (x across, y up, z up the climb): on the landing, its back edge
// flush with the landing's back (author_upstair DEPTH), where the old arched doorway stood.
inline constexpr math::Vec3 kStairPortalOffset{0.0f, StairClimbTuning::kLandingHeight, 4.1f - PortalTuning::kDepthHalf};

// Exit gate trigger box (gate space): inside the opening, within this far of the veil.
inline constexpr float kExitGateTriggerHalf = PortalTuning::kOpeningHalf - 0.25f;
inline constexpr float kExitGateTriggerDepth = PortalTuning::kDepthHalf + 0.3f;
inline constexpr float kGateEntryThrough = 0.9f; // the walk ends this far through the veil

// The arrival gate standing `kArrivalEnd` behind `spawn`, its opening facing along `yaw` (she walks out toward the
// spawn, facing yaw). For map tables: yaw must be a multiple of 90 degrees (PortalPillars is axis-aligned).
[[nodiscard]] constexpr PortalSpot PortalBehindSpawn(const math::Vec3& spawn, int quarterTurns) noexcept
{
    const int q = ((quarterTurns % 4) + 4) % 4;
    const float dx = q == 1 ? 1.0f : q == 3 ? -1.0f : 0.0f; // (sin yaw, cos yaw) for yaw = q * 90 degrees
    const float dz = q == 0 ? 1.0f : q == 2 ? -1.0f : 0.0f;
    return {{spawn.x - dx * PortalTuning::kArrivalEnd, spawn.y, spawn.z - dz * PortalTuning::kArrivalEnd},
            static_cast<float>(q) * (math::kPi / 2.0f)};
}

// The two pillars as walls (lintel and opening left free: the lintel's underside is out of reach). Axis-aligned:
// exact for gates turned by a multiple of 90 degrees.
[[nodiscard]] constexpr std::array<WallBox, 2> PortalPillars(const PortalSpot& portal, int quarterTurns) noexcept
{
    const bool across = (((quarterTurns % 4) + 4) % 4) % 2 == 1; // turned 90 / 270: the pillars line up along z
    std::array<WallBox, 2> out{};
    for (int i = 0; i < 2; ++i)
    {
        const float sign = i == 0 ? -1.0f : 1.0f;
        const float a = sign * PortalTuning::kOpeningHalf;
        const float b = sign * PortalTuning::kPillarOuter;
        const float lo = a < b ? a : b;
        const float hi = a < b ? b : a;
        const math::Vec3& p = portal.position;
        out[static_cast<std::size_t>(i)] =
            across ? WallBox{{p.x - PortalTuning::kDepthHalf, p.y, p.z + lo},
                             {p.x + PortalTuning::kDepthHalf, p.y + PortalTuning::kOpeningHeight, p.z + hi}}
                   : WallBox{{p.x + lo, p.y, p.z - PortalTuning::kDepthHalf},
                             {p.x + hi, p.y + PortalTuning::kOpeningHeight, p.z + PortalTuning::kDepthHalf}};
    }
    return out;
}

// `feet` stands in the exit gate's opening (between the pillars, within reach of the veil, on its floor).
[[nodiscard]] bool InExitGate(const ExitGateSpot& gate, const math::Vec3& feet) noexcept;

// The walk through an exit gate: from `startFeet` (in its opening) straight on through the veil, kGateEntryThrough
// past it on the far side, at walk speed, facing the way she goes (into the gate from whichever side she came).
[[nodiscard]] float GateEntrySeconds(const ExitGateSpot& gate, const math::Vec3& startFeet) noexcept;
[[nodiscard]] StairClimbPose EvaluateGateEntry(const ExitGateSpot& gate, const math::Vec3& startFeet,
                                               float seconds) noexcept;

// Where she stands `seconds` into the walk out of `portal` (the stair climb's pose type: Walk, then Idle at the
// spawn once ArrivalSeconds() have passed).
[[nodiscard]] StairClimbPose EvaluatePortalArrival(const PortalSpot& portal, float seconds) noexcept;

} // namespace game
