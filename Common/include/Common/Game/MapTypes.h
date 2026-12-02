#pragma once

// Building blocks of a map definition (Common/Game/Map.h), kept apart so generated per-map layout headers
// (Common/Game/Maps/*Layout.h) can include them without pulling in the map registry.

#include "Common/Math/MathTypes.h"

#include <cstdint>

namespace game
{

// Axis-aligned solid box (engine space, metres): walls and pillars. Players are pushed out of it on the XZ plane
// while their feet are below `max.y`.
struct WallBox
{
    math::Vec3 min;
    math::Vec3 max;
};

// A named interior region, for "which room is the player in" queries (title bar, tests). Not solid.
struct RoomArea
{
    const char* name;
    math::Vec3 min;
    math::Vec3 max;
};

// A puzzle torch (TorchPuzzle.h): the feet of its stand, on the floor. Its stand is also a WallBox of the map.
struct TorchSpot
{
    math::Vec3 position;
};

// The exit stair (Tools/Soulgem/Assets/dungeon/author_upstair.py): `position` is the middle of the first step's front
// edge on the floor, and the stair climbs along (sin yaw, 0, cos yaw). Its footprint is a WallBox of the map; the
// exit pad in front of it is `padMin..padMax`, which leads to `exitMap` once the map's torch puzzle is solved.
struct StairSpot
{
    math::Vec3 position;
    float yaw;
    math::Vec3 padMin;
    math::Vec3 padMax;
    std::uint8_t exitMap; // a game::MapId (MapTypes.h cannot include Map.h)
};

// A dimension gate (Tools/Soulgem/Assets/dungeon/author_portal.py, Common/Game/Portal.h): `position` is the middle of
// its threshold on the floor, and its opening faces along (sin yaw, 0, cos yaw), the way a player walks out of it.
// A map's first gate is its arrival gate: entering the map, the player walks out of it to the spawn.
struct PortalSpot
{
    math::Vec3 position;
    float yaw;
};

} // namespace game
