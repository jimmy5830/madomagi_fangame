#pragma once

// Map "Test": the ruined-city arena (Tools/Soulgem/Assets/Maps/Test). Open ground; the regular enemies and the
// Walpurgis boss spawn when it loads. The only walls are the pillars of the dimension gate behind the player spawn
// (the origin), which the player walks out of on arrival (Common/Game/Portal.h).

#include "Common/Game/EnemyArchetype.h"
#include "Common/Game/Portal.h"

#include <array>

namespace game::maps
{

// Radius 12 sits between the client's prop rings (8 m, 18 m) and outside the player spawn circle (5 m).
inline constexpr std::array<EnemySpawn, 7> kTestEnemySpawns{{
    {EnemyArchetypeId::Grunt, {4.6f, 0.0f, 11.1f}, math::kPi},
    {EnemyArchetypeId::Grunt, {11.1f, 0.0f, -4.6f}, -math::kPi / 2.0f},
    {EnemyArchetypeId::Grunt, {-4.6f, 0.0f, -11.1f}, 0.0f},
    {EnemyArchetypeId::Grunt, {-11.1f, 0.0f, 4.6f}, math::kPi / 2.0f},
    {EnemyArchetypeId::Ranged, {0.0f, 0.0f, -24.0f}, 0.0f},
    {EnemyArchetypeId::Ranged, {-24.0f, 0.0f, 0.0f}, math::kPi / 2.0f},
    // The boss waits at the far end of the arena (+-50 m), facing the player spawn; aggro 25 m keeps it out of
    // the opening fight until the player walks toward it.
    {EnemyArchetypeId::Walpurgis, {0.0f, 0.0f, 36.0f}, math::kPi},
}};

// The arrival gate: behind the spawn (the origin), opening toward +Z, so she walks out facing the boss's end.
inline constexpr int kTestPortalQuarterTurns = 0;
inline constexpr std::array<PortalSpot, 1> kTestPortals{{PortalBehindSpawn({0.0f, 0.0f, 0.0f}, kTestPortalQuarterTurns)}};
inline constexpr std::array<WallBox, 2> kTestWalls = PortalPillars(kTestPortals[0], kTestPortalQuarterTurns);

// Ribbon sticks (Ribbon.h): a zigzag out from the spawn toward the boss's end, each within RibbonTuning::kMaxRange of
// the next, off the enemy spawn ring (12 m) and short of the boss's aggro radius (25 m from z = 36).
inline constexpr std::array<StickSpot, 4> kTestSticks{{
    {{5.0f, 0.0f, 7.0f}},
    {{-8.0f, 5.0f, 10.0f}},
    {{-15.0f, 8.0f, 3.0f}},
    {{7.0f, 0.0f, -6.0f}},
}};

} // namespace game::maps
