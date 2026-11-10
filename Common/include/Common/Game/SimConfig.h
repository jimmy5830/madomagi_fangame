#pragma once

// Simulation timing shared by Client (prediction ticks) and Server (authoritative GameRoom tick).
// Both sides must step with the same dt, otherwise prediction and reconciliation drift apart.

#include <cstdint>

namespace game
{

inline constexpr std::uint32_t kTickRateHz = 60;
inline constexpr double kTickSeconds = 1.0 / kTickRateHz;

} // namespace game
