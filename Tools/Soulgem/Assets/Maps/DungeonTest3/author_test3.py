"""DungeonTest3: the level below DungeonTest2, a sealed two-storey hall on top of the Test map backdrop.

Run inside Blender on DungeonTest3.blend (a copy of Test.blend; headless is fine):

    blender -b --factory-startup DungeonTest3.blend --python author_test3.py [-- --preview <png>]

It (re)builds the DT_Rooms collection and saves the .blend, then writes the SAME boxes as the C++ tables in
Common/include/Common/Game/Maps/DungeonTest3Layout.h. This script is the single source of the layout: edit the numbers
here and rerun it, never the generated header. Shared helpers: ../maps_kit.py.

Layout (engine space: +X right, +Y up, +Z forward = "up" on the plan; Blender (x, y, z) = engine (x, z, y)):

        +-----------------------------------+
        |                                   |       Hall   the ground floor; the player starts at the origin,
        |              +--------------------+              facing the upper floor (+X)
        |              |  Upper             |       Upper  the upper floor, UPPER_HEIGHT m up against the east wall:
        |      @       |    |    [====]=>   |              too high to jump. Mami throws her ribbon at the stick |
        |    start     |  stick   stair     |              on it and is pulled up (game::Ribbon, the stick stands
        |              +--------------------+              STICK_INSET m in from its edge)
        |                                   |       stair  the exit stair (Upper's floor), climbing east against
        +-----------------------------------+              the wall, open from the start: its pad leads to
                                                           DungeonTest2, out of its South room's stairwell

The upper floor is one solid box: a wall below its top (ResolveWalls), ground on it (game::GroundHeight). Arrows and
the ribbon stop at its edge, so the stick has to be caught from far enough back to see over it.
"""

import math
import os
import sys

sys.dont_write_bytecode = True  # no __pycache__ next to maps_kit.py
sys.path.insert(0, os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")))
import maps_kit as kit  # noqa: E402

HALL_MIN = (-10.0, -13.0)      # engine (x, z) of the hall's interior, inside the walls
HALL_MAX = (19.0, 13.0)
WALL_THICKNESS = 0.5
WALL_HEIGHT = 15.0            # over the stair's gate on the upper floor (3 + 2.4 + 2.25)
UPPER_MIN = (10.0, -3.0)      # the upper floor's footprint, against the east wall
UPPER_MAX = (19.0, 3.0)
UPPER_HEIGHT = 6.0
STICK_INSET = 2.5            # from the upper floor's west edge, on its middle line
STAIR_YAW_DEGREES = 90       # climbing east, its landing against the east wall
STAIR_EXIT_MAP = 1           # game::MapId::DungeonTest2
SPAWN_YAW_DEGREES = 90       # facing the upper floor

WALL_COLOR = (0.40, 0.38, 0.36, 1.0)
POST_COLOR = (0.30, 0.29, 0.28, 1.0)
HALL_FLOOR_COLOR = (0.17, 0.17, 0.20, 1.0)
UPPER_BODY_COLOR = (0.33, 0.31, 0.30, 1.0)
UPPER_FLOOR_COLOR = (0.12, 0.16, 0.26, 1.0)
TRIM_COLOR = (0.22, 0.21, 0.20, 1.0)

COLLECTION = "DT_Rooms"
HEADER = os.path.join(kit.LAYOUT_DIR, "DungeonTest3Layout.h")
SCRIPT = "Tools/Soulgem/Assets/Maps/DungeonTest3/author_test3.py"


# ----------------------------------------------------------------------------------------------- layout

def hall_walls():
    """Four walls outside the interior, and the corner posts between them (no two boxes overlap)."""
    t = WALL_THICKNESS
    (x0, z0), (x1, z1) = HALL_MIN, HALL_MAX
    walls = [
        ((x0, 0.0, z0 - t), (x1, WALL_HEIGHT, z0)),  # south
        ((x0, 0.0, z1), (x1, WALL_HEIGHT, z1 + t)),  # north
        ((x0 - t, 0.0, z0), (x0, WALL_HEIGHT, z1)),  # west
        ((x1, 0.0, z0), (x1 + t, WALL_HEIGHT, z1)),  # east
    ]
    posts = [((x - (t if x == x0 else 0.0), 0.0, z - (t if z == z0 else 0.0)),
              (x + (t if x == x1 else 0.0), WALL_HEIGHT, z + (t if z == z1 else 0.0)))
             for x in (x0, x1) for z in (z0, z1)]
    return walls, posts


def upper_block():
    return (UPPER_MIN[0], 0.0, UPPER_MIN[1]), (UPPER_MAX[0], UPPER_HEIGHT, UPPER_MAX[1])


def upper_middle_z():
    return (UPPER_MIN[1] + UPPER_MAX[1]) * 0.5


def stick_position():
    return UPPER_MIN[0] + STICK_INSET, UPPER_HEIGHT, upper_middle_z()


def stair_position():
    """Middle of the first step's front edge, on the upper floor: the landing's back touches the east wall."""
    return HALL_MAX[0] - kit.STAIR_DEPTH, upper_middle_z()


def upper_trim():
    """A dark band along the top of the upper floor's open sides (west, north, south), so its edge reads from below."""
    (x0, z0), (x1, z1) = UPPER_MIN, UPPER_MAX
    y0, y1, e = UPPER_HEIGHT - 0.25, UPPER_HEIGHT + 0.06, 0.06
    return [((x0 - e, y0, z0 - e), (x0, y1, z1 + e)),
            ((x0, y0, z0 - e), (x1, y1, z0)),
            ((x0, y0, z1), (x1, y1, z1 + e))]


# ----------------------------------------------------------------------------------------------- preview

def render_preview(path):
    sx, sz = stair_position()
    extra = []
    for obj in kit.load_props("Upstair.blend", ("Upstair", "UpstairGlow")).values():
        obj.matrix_world = kit.prop_matrix(sx, UPPER_HEIGHT, sz, STAIR_YAW_DEGREES)
        extra.append(obj)
    centre = ((HALL_MIN[0] + HALL_MAX[0]) * 0.5, (HALL_MIN[1] + HALL_MAX[1]) * 0.5)
    stick_x, _, stick_z = stick_position()
    import bpy  # noqa: E402 (Blender only)
    bpy.ops.mesh.primitive_cylinder_add(radius=0.25, depth=0.1, location=(stick_x, stick_z, 11.0))
    marker = bpy.context.active_object
    marker.data.materials.append(kit.material("DT_PreviewStick", (1.0, 0.45, 0.05, 1.0)))
    for c in list(marker.users_collection):
        c.objects.unlink(marker)
    extra.append(marker)
    kit.render_plan(path, COLLECTION, centre, 28.0, extra, (0.0, 0.0), size=(900, 700))


# ----------------------------------------------------------------------------------------------- C++ header

def header_body(walls, rooms, stair, pad, stick):
    body = kit.cpp_boxes(
        "WallBox", "kDungeonTest3Walls", walls,
        [f"Hall walls and corner posts ({WALL_HEIGHT:g} m), then the upper floor ({UPPER_HEIGHT:g} m up: a wall below its "
         "top, ground",
         "on it, game::GroundHeight) and the exit stair on it. Arrows and the ribbon stop at all of them."])
    body += [
        "// Room interiors, for 'which room am I in' queries (XZ only: the upper floor first, it lies inside the hall).",
        f"inline constexpr std::array<RoomArea, {len(rooms)}> kDungeonTest3Rooms{{{{",
    ]
    body += [f'    {{"{name}", {kit.cpp_vec(lo)}, {kit.cpp_vec(hi)}}},' for name, lo, hi in rooms]
    pad_lo, pad_hi = pad
    body += [
        "}};",
        "",
        "// Exit stair on the upper floor, open from the start (no torches): first step's front edge middle, climb yaw,",
        "// exit pad, destination map (game::MapId).",
        "inline constexpr std::array<StairSpot, 1> kDungeonTest3Stairs{{",
        f"    {{{kit.cpp_vec((stair[0], UPPER_HEIGHT, stair[1]))}, {math.radians(STAIR_YAW_DEGREES):.6f}f, "
        f"{kit.cpp_vec(pad_lo)}, {kit.cpp_vec(pad_hi)}, {STAIR_EXIT_MAP}}},",
        "}};",
        "",
        "// The ribbon stick on the upper floor (game::Ribbon): the way up from the hall.",
        "inline constexpr std::array<StickSpot, 1> kDungeonTest3Sticks{{",
        f"    {{{kit.cpp_vec(stick)}}},",
        "}};",
        "",
        "// The player starts at the origin, in the hall, facing the upper floor.",
        f"inline constexpr float kDungeonTest3SpawnYaw = {math.radians(SPAWN_YAW_DEGREES):.6f}f;",
        "",
    ]
    return body


def main(argv):
    args = argv[argv.index("--") + 1:] if "--" in argv else []
    preview = args[args.index("--preview") + 1] if "--preview" in args else None

    collection = kit.rebuild_collection(COLLECTION)
    walls, posts = hall_walls()
    kit.box_object("DT_Walls", walls, kit.material("DT_Wall", WALL_COLOR), collection)
    kit.box_object("DT_Posts", posts, kit.material("DT_Post", POST_COLOR), collection)
    hall_lo = (HALL_MIN[0], 0.0, HALL_MIN[1])
    hall_hi = (HALL_MAX[0], WALL_HEIGHT, HALL_MAX[1])
    kit.box_object("DT_Hall_Floor", [(hall_lo, (hall_hi[0], kit.FLOOR_HEIGHT, hall_hi[2]))],
                   kit.material("DT_Hall_Floor", HALL_FLOOR_COLOR), collection)
    upper_lo, upper_hi = upper_block()
    kit.box_object("DT_Upper_Body", [upper_block()], kit.material("DT_Upper_Body", UPPER_BODY_COLOR), collection)
    kit.box_object("DT_Upper_Floor",
                   [((upper_lo[0], UPPER_HEIGHT, upper_lo[2]), (upper_hi[0], UPPER_HEIGHT + kit.FLOOR_HEIGHT, upper_hi[2]))],
                   kit.material("DT_Upper_Floor", UPPER_FLOOR_COLOR), collection)
    kit.box_object("DT_Upper_Trim", upper_trim(), kit.material("DT_Upper_Trim", TRIM_COLOR), collection)
    kit.cut_ground([], "DT_Cutters")  # no stairwell here: make sure no stale cut lingers on the copied backdrop

    stair = stair_position()
    stair_solid, pad = kit.exit_stair_boxes(stair, UPPER_HEIGHT, STAIR_YAW_DEGREES)
    rooms = [("Upper", (upper_lo[0], UPPER_HEIGHT, upper_lo[2]), (upper_hi[0], WALL_HEIGHT, upper_hi[2])),
             ("Hall", hall_lo, hall_hi)]
    all_walls = walls + posts + [upper_block(), stair_solid]

    kit.save_blend()
    kit.write_header(HEADER, SCRIPT, "DungeonTest3.blend", header_body(all_walls, rooms, stair, pad, stick_position()))
    print(f"[DungeonTest3] hall + upper floor, 1 stair, 1 stick, {len(all_walls)} collision boxes -> {HEADER}")
    print(f"[DungeonTest3] highest ground under the hall: {kit.highest_ground(hall_lo, hall_hi):.3f} m "
          f"(the floor slab's top is {kit.FLOOR_HEIGHT} m)")
    if preview is not None:
        render_preview(preview)  # after the save: the preview objects never reach the .blend


main(sys.argv)
