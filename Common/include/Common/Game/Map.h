#pragma once

// Maps as DATA, shared by Client and Server (same rule as EnemyArchetype: one table both sides read).
// A map is its enemy spawn table, its solid walls and its named rooms. The rendered backdrop is client-only
// (kMapAssets in Client/src/main.cpp), cooked from Tools/Soulgem/Assets/Maps/<name>/source/<name>.blend.
//
//   Test          ruined-city arena, enemies + Walpurgis boss (the default map); a dimension gate behind the spawn,
//                 whose two pillars are its only walls (Portal.h); four ribbon sticks for Mami (Ribbon.h)
//   DungeonTest2  copy of Test with a sealed grid of seven walled rooms and no enemies (Maps/DungeonTest2/author_test2.py),
//                 three columns by three rows, the origin in the middle of the bottom row:
//                     . Gallery .        Gallery  the dart minigame (DartGallery.h): entering it starts five moving
//                   West  Hall  East              dartboards only Mami's musket breaks; all five broken = the gated
//                 SouthW South SouthE             West / East torches appear (TorchPuzzle::Unlock)
//                 South (origin): the stairwell up from DungeonTest3 against its south wall (the arrival); SouthW /
//                 SouthE: a puzzle torch each. Hall: two storeys, its upper floor a block in the middle with Mami's
//                 ribbon stick on it and the exit gate (MapDefinition::exitGates) to Test in front of the stick, open
//                 once all four torches burn. Walls stop players (ResolveWalls) and arrows (combat::ValidateArrowWalls).
//   DungeonTest3  the level below DungeonTest2 (Maps/DungeonTest3/author_test3.py): one sealed hall whose east part is
//                 an upper floor 3 m up. The player starts on the ground floor (the origin), throws Mami's ribbon at
//                 the stick on the upper floor to get up there, and its open exit stair climbs to DungeonTest2.
//
// Raised floors are walls too: a WallBox whose top she is above is ground under her feet (GroundHeight).

#include "Common/Game/EnemyArchetype.h"
#include "Common/Game/MapTypes.h"
#include "Common/Game/Maps/DungeonTest2Layout.h"
#include "Common/Game/Maps/DungeonTest3Layout.h"
#include "Common/Game/Maps/TestMap.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace game
{

enum class MapId : std::uint8_t
{
    Test = 0,
    DungeonTest2 = 1,
    DungeonTest3 = 2,
    Count
};

// The map the game starts on (client launch, a room created without one): the first floor of the dungeon chain
// DungeonTest3 -> DungeonTest2 -> Test.
inline constexpr MapId kDefaultMap = MapId::DungeonTest3;

struct MapDefinition
{
    const char* name;
    std::span<const EnemySpawn> enemySpawns; // placed when the map loads (server room / offline client)
    std::span<const WallBox> walls;          // solid for players (ResolveWalls)
    std::span<const RoomArea> rooms;         // named interiors (FindRoom)
    std::span<const TorchSpot> torches;      // puzzle torches (TorchPuzzle); their stands are in `walls` too
    std::span<const StairSpot> stairs;       // exit stairs, unsealed by the solved puzzle; footprints in `walls`
    std::span<const PortalSpot> portals;     // dimension gates; the first is the arrival gate (Portal.h)
    std::span<const StickSpot> sticks;       // ribbon sticks Mami can pull herself to (Ribbon.h)
    std::span<const StairwellSpot> stairwells; // stairs up from the level below; the first is the arrival stair,
                                               // ahead of any gate (StairClimb.h EvaluateStairwellArrival)
    float spawnYaw = 0.0f;                   // facing at the spawn (the origin) when no arrival plays
    std::span<const ExitGateSpot> exitGates; // gates out of the map, opened by the solved puzzle (Portal.h); pillars
                                             // in `walls`
    std::span<const DartGallerySpot> dartGalleries; // the gimmick minigame unlocking gated torches (DartGallery.h)
};

inline constexpr std::array<MapDefinition, static_cast<std::size_t>(MapId::Count)> kMaps{{
    {"Test", maps::kTestEnemySpawns, maps::kTestWalls, {}, {}, {}, maps::kTestPortals, maps::kTestSticks},
    {"DungeonTest2", {}, maps::kDungeonTest2Walls, maps::kDungeonTest2Rooms, maps::kDungeonTest2Torches, {}, {},
     maps::kDungeonTest2Sticks, maps::kDungeonTest2Stairwells, maps::kDungeonTest2SpawnYaw, maps::kDungeonTest2ExitGates,
     maps::kDungeonTest2DartGalleries},
    {"DungeonTest3", {}, maps::kDungeonTest3Walls, maps::kDungeonTest3Rooms, {}, maps::kDungeonTest3Stairs, {},
     maps::kDungeonTest3Sticks, {}, maps::kDungeonTest3SpawnYaw},
}};

[[nodiscard]] constexpr bool IsValidMap(std::uint8_t value) noexcept
{
    return value < static_cast<std::uint8_t>(MapId::Count);
}

[[nodiscard]] constexpr const MapDefinition& GetMap(MapId id) noexcept
{
    return kMaps[static_cast<std::size_t>(id)];
}

// Pushes a vertical character (feet position, planar radius) out of every wall it overlaps, on the XZ plane.
// A wall whose top is at or below the feet is stepped over (ignored). Called after the planar move by both the
// client's prediction and the server's Integrate, so both resolve to the same position. Movement per tick
// (<= 0.1 m at 6 m/s, 60 Hz) is far below the thinnest wall (0.5 m), so a single overlap test cannot tunnel.
[[nodiscard]] math::Vec3 ResolveWalls(math::Vec3 feet, float radius, std::span<const WallBox> walls) noexcept;

// The floor under `feet`: the highest top of a wall whose XZ footprint holds the feet and which is at most
// kGroundSnap above them (she is standing on it, or falling onto it this tick); 0 (the ground plane) if none.
inline constexpr float kGroundSnap = 0.05f;
[[nodiscard]] float GroundHeight(const math::Vec3& feet, std::span<const WallBox> walls) noexcept;

// The room whose interior contains `feet` on the XZ plane, or nullptr (doorways, open ground).
[[nodiscard]] const RoomArea* FindRoom(const math::Vec3& feet, std::span<const RoomArea> rooms) noexcept;

} // namespace game
