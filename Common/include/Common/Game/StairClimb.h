#pragma once

// The walk up the dungeon's exit stair (MapDefinition::stairs) once its pad is reached with every torch lit:
//
//   approach  walk from where the player stepped on the pad to the foot of the flight   (M_Walk, walk speed)
//   climb     up the flight, one step per half cycle of M_StairClimb                    (author_climb.py)
//   landing   a few steps across the landing into the glowing arch                       (M_Walk)
//   arrived   standing in the arch                                                       (M_Idle)
//
// A pure function of (stair, start, time): the client's exit cutscene samples it every tick (MapTransitionCutscene), and
// it is deterministic, so a room could move a player along the very same path. Stair space as StairSpot / Upstair:
// x across, z up the climb from the first step's front edge (yaw), y up.

#include "Common/Game/MapTypes.h"
#include "Common/Game/SimConfig.h"
#include "Common/Math/MathTypes.h"

#include <cstdint>

namespace game
{

struct StairClimbTuning
{
    // Upstair.blend (Tools/Soulgem/Assets/dungeon/author_upstair.py): STEPS x RISE x RUN, landing on top.
    static constexpr int kSteps = 8;
    static constexpr float kRise = 0.3f;
    static constexpr float kRun = 0.4f;
    static constexpr float kLandingHeight = kSteps * kRise; // 2.4 m
    // M_StairClimb (Tools/Soulgem/Assets/Player/kaname-madoka/author_climb.py): CLIMB_FRAMES at the scene's 23.976 fps is
    // one cycle = two steps. Played at this speed the planted foot stays on its tread.
    static constexpr float kClimbCycleSeconds = 22.0f * 1001.0f / 24000.0f;
    static constexpr float kClimbSpeed = 2.0f * kRun / kClimbCycleSeconds; // m/s along the flight (~0.87)
    // author_climb FRONT_RISE = 0.8: the root rides this far above the line through the step nosings, which puts
    // the front foot on the next tread and the back foot on the one below.
    static constexpr float kRootLift = kRise * (1.0f - 0.8f);
    static constexpr float kWalkSpeed = MovementTuning::kWalkSpeed; // approach and landing: M_Walk's own speed
    static constexpr float kClimbStartZ = 0.0f;            // root over the first step's front edge: clip phase 0
    static constexpr float kClimbEndZ = kSteps * kRun;     // both feet on the landing
    static constexpr float kArchZ = 3.75f;                 // stops inside the arch (landing back at DEPTH 4.1)
};

enum class StairClimbMotion : std::uint8_t
{
    Walk,  // approach and landing
    Climb, // on the flight: M_StairClimb from its first frame
    Idle,  // arrived
};

struct StairClimbPose
{
    math::Vec3 feet;
    float yaw; // facing (the stair's climb yaw, except while turning toward the flight on the approach)
    StairClimbMotion motion;
};

// The three phase lengths (seconds) for a climb starting at `startFeet`.
struct StairClimbTimes
{
    float approach;
    float climb;
    float landing;
    [[nodiscard]] constexpr float Total() const noexcept { return approach + climb + landing; }
};

// The climb up out of a stairwell (game::StairwellSpot) into the map it opens on: the same flight upside down in the
// floor, its landing being the floor itself. In the dark at the bottom she walks onto the first step, climbs to the
// floor (M_StairClimb, like the exit stair), and walks a few steps away from the opening.
struct StairwellTuning
{
    static constexpr float kDepth = StairClimbTuning::kLandingHeight; // the pit's floor, below the room's
    static constexpr float kStartZ = -0.9f;   // she starts this far in front of the first step, at the bottom
    static constexpr float kWalkOutZ = StairClimbTuning::kClimbEndZ + 1.2f; // ... and stops this far up the climb
    [[nodiscard]] static constexpr float ArrivalSeconds() noexcept
    {
        return (StairClimbTuning::kClimbStartZ - kStartZ) / StairClimbTuning::kWalkSpeed +
               (StairClimbTuning::kClimbEndZ - StairClimbTuning::kClimbStartZ) / StairClimbTuning::kClimbSpeed +
               (kWalkOutZ - StairClimbTuning::kClimbEndZ) / StairClimbTuning::kWalkSpeed;
    }
};

// Where she stands `seconds` into the climb out of `stairwell` (Walk, Climb, Walk, then Idle once ArrivalSeconds()
// have passed, on the floor beyond the opening).
[[nodiscard]] StairClimbPose EvaluateStairwellArrival(const StairwellSpot& stairwell, float seconds) noexcept;

[[nodiscard]] StairClimbTimes StairClimbTimesFrom(const StairSpot& stair, const math::Vec3& startFeet) noexcept;

// Where the player stands `seconds` after starting the climb from `startFeet`. Past the end: arrived, in the arch.
[[nodiscard]] StairClimbPose EvaluateStairClimb(const StairSpot& stair, const math::Vec3& startFeet,
                                                float seconds) noexcept;

} // namespace game
