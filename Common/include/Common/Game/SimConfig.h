#pragma once

// Simulation timing shared by Client (prediction ticks) and Server (authoritative GameRoom tick).
// Both sides must step with the same dt, otherwise prediction and reconciliation drift apart.

#include <cstdint>

namespace game
{

inline constexpr std::uint32_t kTickRateHz = 60;
inline constexpr double kTickSeconds = 1.0 / kTickRateHz;

// Shared movement limits. The server integrates with these, so a client can never move
// faster than this no matter how many input packets it sends (input is applied per tick).
struct MovementTuning
{
    static constexpr float kMoveSpeed = 6.0f;        // m/s running (Left Shift) and the hard cap; M_Run is authored to it
    // m/s default ground speed; M_Walk is authored to it:
    //   2 * STRIDE_HALF * COOK_SCALE / (WALK_FRAMES / 2 / fps) = 2 * 1.05 * 0.26 / (10 / 24) (author_locomotion.py)
    static constexpr float kWalkSpeed = 1.31f;
    static constexpr float kArenaHalfExtent = 50.0f; // square arena, +-50 m on X and Z

    // Gravity pulls along -Y; a jump launches along +Y (opposite to gravity).
    // Apex height = kJumpSpeed^2 / (2 * kGravity) ~= 1.03 m, airtime = 2 * kJumpSpeed / kGravity ~= 0.92 s.
    static constexpr float kGravity = 9.81f;  // m/s^2
    static constexpr float kJumpSpeed = 4.5f; // m/s, initial upward velocity
};

} // namespace game
