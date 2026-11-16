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
    static constexpr float kMoveSpeed = 5.0f;        // m/s on the ground
    static constexpr float kArenaHalfExtent = 50.0f; // square arena, +-50 m on X and Z
};

} // namespace game
