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
// A gated torch (gated = 1) is not there until the map's gimmick is cleared (DartGallery.h: DungeonTest2's dart
// minigame): no stand drawn, nothing for an arrow to strike. Its stand has no WallBox (the wall table is constexpr and
// cannot appear later): once there it is drawn and shot like any other, but not solid.
struct TorchSpot
{
    math::Vec3 position;
    std::uint8_t gated = 0;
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

// A stairwell coming up through the floor from the level below (Maps/DungeonTest2/author_test2.py builds the pit and
// cuts the ground for it): the arrival point of a map entered by a lower map's exit stair. `position` is the middle of
// the first step's front edge at the BOTTOM of the pit (StairwellTuning::kDepth below the floor), and the flight climbs
// along (sin yaw, 0, cos yaw) up to the floor, with the same steps as the exit stair (StairClimbTuning). The pit and
// its railing are one WallBox of the map. Entering the map, the player climbs out of it (game::EvaluateStairwellArrival).
struct StairwellSpot
{
    math::Vec3 position;
    float yaw;
};

// A dimension gate (Tools/Soulgem/Assets/dungeon/author_portal.py, Common/Game/Portal.h): `position` is the middle of
// its threshold on the floor, and its opening faces along (sin yaw, 0, cos yaw), the way a player walks out of it.
// A map's first gate is its arrival gate: entering the map, the player walks out of it to the spawn.
struct PortalSpot
{
    math::Vec3 position;
    float yaw;
};

// An exit gate: a dimension gate (as PortalSpot) that leads to `exitMap` once the map's torch puzzle is solved. Its
// opening faces along (sin yaw, 0, cos yaw); walking into its veil from either side starts the exit cutscene
// (game::InExitGate, client MapTransitionCutscene). Its pillars are WallBoxes of the map (game::PortalPillars).
struct ExitGateSpot
{
    math::Vec3 position;
    float yaw;
    std::uint8_t exitMap; // a game::MapId (MapTypes.h cannot include Map.h)
};

// A dart gallery (DartGallery.h): the room a gimmick minigame runs in. Entering `areaMin..areaMax` (XZ) starts it;
// its moving dartboards fly about `centre`, facing along (sin yaw, 0, cos yaw), toward the door a player comes in by.
struct DartGallerySpot
{
    math::Vec3 areaMin;
    math::Vec3 areaMax;
    math::Vec3 centre;
    float yaw;
};

// A ribbon stick (Tools/Soulgem/Assets/stick/author_stick.py, Common/Game/Ribbon.h): a thin black pole Mami can throw
// her ribbon at and pull herself to. `position` is the foot of the pole on the floor; it stands RibbonTuning::kStickHeight
// tall. Not solid (no WallBox): the ribbon wraps it, and she stops beside it.
struct StickSpot
{
    math::Vec3 position;
};

} // namespace game
