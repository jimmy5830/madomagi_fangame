#pragma once

// Maps as DATA, shared by Client and Server (same rule as EnemyArchetype: one table both sides read).
// A map is its enemy spawn table, its solid walls and its named rooms. The rendered backdrop is client-only
// (kMapAssets in Client/src/main.cpp), cooked from Tools/Soulgem/Assets/Maps/<name>/source/<name>.blend.
//
//   Test          ruined-city arena, enemies + Walpurgis boss (the default map); a dimension gate behind the spawn,
//                 whose two pillars are its only walls (Portal.h)
//   DungeonTest2  copy of Test with a sealed T of four walled rooms and no enemies (Maps/DungeonTest2/author_rooms.py):
//                 Start (origin) with the exit stair to Test, North / West / East with a puzzle torch each, see
//                 TorchPuzzle.h. Walls stop players (ResolveWalls) and arrows (combat::ValidateArrowWalls).

#include "Common/Game/EnemyArchetype.h"
#include "Common/Game/MapTypes.h"
#include "Common/Game/Maps/DungeonTest2Layout.h"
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
    Count
};

inline constexpr MapId kDefaultMap = MapId::Test;

struct MapDefinition
{
    const char* name;
    std::span<const EnemySpawn> enemySpawns; // placed when the map loads (server room / offline client)
    std::span<const WallBox> walls;          // solid for players (ResolveWalls)
    std::span<const RoomArea> rooms;         // named interiors (FindRoom)
    std::span<const TorchSpot> torches;      // puzzle torches (TorchPuzzle); their stands are in `walls` too
    std::span<const StairSpot> stairs;       // exit stairs, unsealed by the solved puzzle; footprints in `walls`
    std::span<const PortalSpot> portals;     // dimension gates; the first is the arrival gate (Portal.h)
};

inline constexpr std::array<MapDefinition, static_cast<std::size_t>(MapId::Count)> kMaps{{
    {"Test", maps::kTestEnemySpawns, maps::kTestWalls, {}, {}, {}, maps::kTestPortals},
    {"DungeonTest2", {}, maps::kDungeonTest2Walls, maps::kDungeonTest2Rooms, maps::kDungeonTest2Torches,
     maps::kDungeonTest2Stairs, {}},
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

// The room whose interior contains `feet` on the XZ plane, or nullptr (doorways, open ground).
[[nodiscard]] const RoomArea* FindRoom(const math::Vec3& feet, std::span<const RoomArea> rooms) noexcept;

} // namespace game
