"""DungeonTest2: the torch-puzzle dungeon, seven rooms on a 3 x 3 grid on top of the Test map backdrop.

Run inside Blender on DungeonTest2.blend (headless is fine):

    blender -b --factory-startup DungeonTest2.blend --python author_test2.py [-- --preview <png>]

It (re)builds the DT_Rooms collection (and DT_Cutters, the box the stairwell cuts out of the backdrop ground) and saves
the .blend, then writes the SAME boxes as the C++ collision table Common/include/Common/Game/Maps/DungeonTest2Layout.h.
This script is the single source of the layout: edit the numbers here and rerun it, never the generated header, so
what you see and what you collide with cannot drift apart. --preview also renders a top-down plan of the rooms with
the torches, the gate and the player's start drawn in. Shared helpers: ../maps_kit.py.

Layout (engine space: +X right, +Y up, +Z forward = "up" on the plan; the map cooks with --forward=+Y, so Blender
(x, y, z) = engine (x, z, y)). Rooms sit on a grid of CELL x CELL m cells (column = x / CELL, row = z / CELL, the
origin in the middle of the bottom row); walls run along the cell edges, and a DOOR_WIDTH m door opens in the middle
of every wall two rooms share. The outside walls are closed: the dungeon is sealed. Plan (the user's sketch, rows top
to bottom = 1..3, columns left to right = 1..3):

                    +-----------+
                    |  Gallery  |      Gallery (0, 2)  row 1 col 2: the dart minigame (game::DartGallery). Entering
                    |  D  D  D  |                      it starts five moving dartboards only Mami's musket breaks;
        +-----------+--- ---+---+-----------+          all five broken = the West / East torches appear
        |   West    |  Hall [G] |   East    |      Hall (0, 1)  row 2 col 2: two storeys (HALL_HEIGHT m walls). Its
        |    (T)    ]  [UPPER]  [    (T)    |                   upper floor is a block in the middle, UPPER_HEIGHT m up
        +-----------+--- | ---+-----------+                   (out of a jump's reach): Mami's ribbon stick | on its
        |  SouthW   |   South   |  SouthE   |                   middle, the exit gate [G] to Test just north of it
        |     T     ]   start   [     T     |      West / East (+-1, 1): a gated torch (T) each, there once the gallery
        +-----------+---[W]-----+-----------+                   is cleared
                                                   SouthW / SouthE (+-1, 0): a puzzle torch each
                                                   South (0, 0)  row 3 col 2: the stairwell [W] up from DungeonTest3
                                                                 against its south wall: entering the map, she climbs
                                                                 out of it toward the hall (the arrival)

Every torch lit (all four) -> the gate on the upper floor opens -> walking into its veil leads to Test.

Arrows stop at walls (combat::ValidateArrowWalls), so each torch has to be shot from inside its room or through its
door. Walls of two rooms of different heights take the taller one; the door gaps above WALL_HEIGHT are closed by a
drawn lintel (not collision: nobody reaches it).
"""

import math
import os
import sys

import bpy

sys.dont_write_bytecode = True  # no __pycache__ next to maps_kit.py
sys.path.insert(0, os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")))
import maps_kit as kit  # noqa: E402

CELL = 14.0             # m, room pitch: walls on the cell edges
WALL_THICKNESS = 0.5    # centred on the cell edge
WALL_HEIGHT = 4.0       # every room but the hall
HALL_HEIGHT = 9.0       # the two-storey hall: over its upper floor, the stick on it and the gate
DOOR_WIDTH = 3.0

WALL_COLOR = (0.42, 0.40, 0.37, 1.0)
POST_COLOR = (0.30, 0.29, 0.28, 1.0)
LINTEL_COLOR = (0.34, 0.32, 0.30, 1.0)
THRESHOLD_COLOR = (0.26, 0.25, 0.24, 1.0)
WELL_COLOR = (0.16, 0.15, 0.15, 1.0)
WELL_STEP_COLOR = (0.36, 0.35, 0.37, 1.0)
RAIL_COLOR = (0.22, 0.20, 0.19, 1.0)
UPPER_BODY_COLOR = (0.33, 0.31, 0.30, 1.0)
UPPER_FLOOR_COLOR = (0.12, 0.16, 0.26, 1.0)
TRIM_COLOR = (0.22, 0.21, 0.20, 1.0)

TORCH_NONE, TORCH, TORCH_GATED = 0, 1, 2
# name, cell (column, row), floor colour (linear), torch, wall height
ROOMS = (
    ("South", (0, 0), (0.16, 0.14, 0.20, 1.0), TORCH_NONE, WALL_HEIGHT),
    ("SouthW", (-1, 0), (0.10, 0.17, 0.28, 1.0), TORCH, WALL_HEIGHT),
    ("SouthE", (1, 0), (0.10, 0.17, 0.28, 1.0), TORCH, WALL_HEIGHT),
    ("Hall", (0, 1), (0.20, 0.20, 0.22, 1.0), TORCH_NONE, HALL_HEIGHT),
    ("West", (-1, 1), (0.17, 0.12, 0.27, 1.0), TORCH_GATED, WALL_HEIGHT),
    ("East", (1, 1), (0.17, 0.12, 0.27, 1.0), TORCH_GATED, WALL_HEIGHT),
    ("Gallery", (0, 2), (0.27, 0.17, 0.10, 1.0), TORCH_NONE, WALL_HEIGHT),
)
SPAWN_YAW_DEGREES = 0    # at the origin (South), facing the hall

# Puzzle torches stand in the middle of their rooms. Stand box = TorchTuning (Common/Game/TorchPuzzle.h).
TORCH_FOOTPRINT_HALF = 0.35  # = TorchTuning::kFootprintHalf
TORCH_HEIGHT = 1.46          # = TorchTuning::kStandHeight

# Stairwell up from DungeonTest3 (game::StairwellSpot): in the South room against its south wall, climbing north.
WELL_ROOM = "South"
WELL_X = 0.0                 # across, from the room's middle
WELL_TOP_Z = -2.0            # the opening's far edge, from the room's middle (she walks out past it, to the origin)
WELL_YAW_DEGREES = 0

# The hall's upper floor: a solid block in its middle (a wall below its top, ground on it: game::GroundHeight).
UPPER_ROOM = "Hall"
UPPER_HALF = 2.5             # half its side
UPPER_HEIGHT = 4.0           # above a jump's apex (~1 m): only Mami's ribbon gets her up
STICK_OFFSET = (0.0, 0.0)    # the ribbon stick, from the upper floor's middle (x, z)
GATE_OFFSET_Z = 1.4          # the exit gate, north of the stick ...
GATE_YAW_DEGREES = 180       # ... its opening facing the stick (she walks north into it)
GATE_EXIT_MAP = 0            # game::MapId::Test

# Portal.blend / game::PortalTuning (gate space: x across, z through the opening).
GATE_OPENING_HALF = 1.1
GATE_PILLAR_OUTER = 1.5
GATE_DEPTH_HALF = 0.225
GATE_OPENING_HEIGHT = 1.9

# The dart gallery (game::DartGallerySpot): the whole room starts it; the boards face its door (south, yaw 180).
GALLERY_ROOM = "Gallery"
GALLERY_YAW_DEGREES = 180

COLLECTION = "DT_Rooms"
CUTTERS = "DT_Cutters"
HEADER = os.path.join(kit.LAYOUT_DIR, "DungeonTest2Layout.h")
SCRIPT = "Tools/Soulgem/Assets/Maps/DungeonTest2/author_test2.py"


# ----------------------------------------------------------------------------------------------- layout

def room(name):
    return next(r for r in ROOMS if r[0] == name)


def room_cell(name):
    return room(name)[1]


def cell_bounds(cell):
    """Engine (x0, x1, z0, z1) of a cell's edges (wall centre lines)."""
    col, row = cell
    return (col - 0.5) * CELL, (col + 0.5) * CELL, (row - 0.5) * CELL, (row + 0.5) * CELL


def interior(cell, height=WALL_HEIGHT):
    """Engine AABB of a room's floor inside its walls."""
    x0, x1, z0, z1 = cell_bounds(cell)
    h = WALL_THICKNESS * 0.5
    return (x0 + h, 0.0, z0 + h), (x1 - h, height, z1 - h)


def cell_centre(cell):
    return cell[0] * CELL, cell[1] * CELL


def edges():
    """Every cell edge some room has, once: (axis, fixed coordinate, lo, hi, door middle or None, height).

    axis 'x' = the edge runs along X at z = fixed; 'z' = along Z at x = fixed. A door opens where both sides are rooms;
    a shared wall is as tall as the taller room."""
    heights = {cell: height for _, cell, _, _, height in ROOMS}
    found = {}
    for cell, height in heights.items():
        col, row = cell
        x0, x1, z0, z1 = cell_bounds(cell)
        for key, neighbour, edge in (
                (("x", z0), (col, row - 1), ("x", z0, x0, x1)),
                (("x", z1), (col, row + 1), ("x", z1, x0, x1)),
                (("z", x0), (col - 1, row), ("z", x0, z0, z1)),
                (("z", x1), (col + 1, row), ("z", x1, z0, z1))):
            door = None
            tall = height
            if neighbour in heights:
                door = (edge[2] + edge[3]) * 0.5
                tall = max(height, heights[neighbour])
            found[(key, edge[2])] = (*edge, door, tall)
    return sorted(found.values(), key=lambda e: e[:4])


def wall_boxes():
    """Wall segments between the corner posts (doors cut out of shared walls), the corner posts themselves (as tall as
    the tallest wall meeting there), and the doors.

    Segments stop half a wall short of each grid vertex, where one post stands, so no two boxes overlap (overlapping
    coplanar faces would flicker)."""
    h = WALL_THICKNESS * 0.5
    walls, posts, doors = [], {}, []
    for axis, fixed, lo, hi, door, height in edges():
        spans = [(lo + h, hi - h)]
        if door is not None:
            spans = [(lo + h, door - DOOR_WIDTH * 0.5), (door + DOOR_WIDTH * 0.5, hi - h)]
            doors.append((axis, fixed, door, height))
        for a, b in spans:
            if axis == "x":
                walls.append(((a, 0.0, fixed - h), (b, height, fixed + h)))
            else:
                walls.append(((fixed - h, 0.0, a), (fixed + h, height, b)))
        for end in (lo, hi):
            vertex = (end, fixed) if axis == "x" else (fixed, end)
            posts[vertex] = max(posts.get(vertex, 0.0), height)
    post_boxes = [((x - h, 0.0, z - h), (x + h, height, z + h)) for (x, z), height in sorted(posts.items())]
    return walls, post_boxes, doors


def threshold_boxes(doors):
    """Floor slabs in the door gaps, so the floor runs through from room to room."""
    h = WALL_THICKNESS * 0.5
    w = DOOR_WIDTH * 0.5
    out = []
    for axis, fixed, mid, _ in doors:
        if axis == "x":
            out.append(((mid - w, 0.0, fixed - h), (mid + w, kit.FLOOR_HEIGHT, fixed + h)))
        else:
            out.append(((fixed - h, 0.0, mid - w), (fixed + h, kit.FLOOR_HEIGHT, mid + w)))
    return out


def lintel_boxes(doors):
    """Drawn only: the wall above a door gap in a wall taller than WALL_HEIGHT (the hall's), so its doors are doors."""
    h = WALL_THICKNESS * 0.5
    w = DOOR_WIDTH * 0.5
    out = []
    for axis, fixed, mid, height in doors:
        if height <= WALL_HEIGHT:
            continue
        if axis == "x":
            out.append(((mid - w, WALL_HEIGHT, fixed - h), (mid + w, height, fixed + h)))
        else:
            out.append(((fixed - h, WALL_HEIGHT, mid - w), (fixed + h, height, mid + w)))
    return out


def torch_spots():
    """(x, z, gated) of every torch, in table order: the ungated ones first."""
    spots = [(*cell_centre(cell), torch == TORCH_GATED) for _, cell, _, torch, _ in ROOMS if torch != TORCH_NONE]
    return sorted(spots, key=lambda s: s[2])


def torch_box(x, z):
    h = TORCH_FOOTPRINT_HALF
    return (x - h, 0.0, z - h), (x + h, TORCH_HEIGHT, z + h)


def well_position():
    """Middle of the stairwell's first step's front edge (at the bottom of the pit), engine (x, z)."""
    cx, cz = cell_centre(room_cell(WELL_ROOM))
    return kit.stair_to_world((cx + WELL_X, cz + WELL_TOP_Z), WELL_YAW_DEGREES, 0.0, -kit.WELL_TOP)


def upper_middle():
    return cell_centre(room_cell(UPPER_ROOM))


def upper_block():
    cx, cz = upper_middle()
    return (cx - UPPER_HALF, 0.0, cz - UPPER_HALF), (cx + UPPER_HALF, UPPER_HEIGHT, cz + UPPER_HALF)


def upper_trim():
    """A dark band round the top of the upper floor's four sides, so its edge reads from below."""
    (x0, _, z0), (x1, _, z1) = upper_block()
    y0, y1, e = UPPER_HEIGHT - 0.25, UPPER_HEIGHT + 0.06, 0.06
    return [((x0 - e, y0, z0 - e), (x0, y1, z1 + e)),
            ((x1, y0, z0 - e), (x1 + e, y1, z1 + e)),
            ((x0, y0, z0 - e), (x1, y1, z0)),
            ((x0, y0, z1), (x1, y1, z1 + e))]


def stick_position():
    cx, cz = upper_middle()
    return cx + STICK_OFFSET[0], UPPER_HEIGHT, cz + STICK_OFFSET[1]


def gate_position():
    x, y, z = stick_position()
    return x, y, z + GATE_OFFSET_Z


def gate_pillars():
    """game::PortalPillars for a gate turned by a multiple of 180 degrees (its pillars line up along x)."""
    x, y, z = gate_position()
    out = []
    for sign in (-1.0, 1.0):
        a, b = sign * GATE_OPENING_HALF, sign * GATE_PILLAR_OUTER
        out.append(((x + min(a, b), y, z - GATE_DEPTH_HALF), (x + max(a, b), y + GATE_OPENING_HEIGHT, z + GATE_DEPTH_HALF)))
    return out


def gallery_area():
    lo, hi = interior(room_cell(GALLERY_ROOM))
    return lo, hi


# ----------------------------------------------------------------------------------------------- preview

def render_preview(path):
    """Top-down plan: DT_Rooms only, the props placed as the engine places them, a blue disc at the player start."""
    extra = []
    torch = kit.load_props("Torch.blend", ("TorchStand", "TorchFlame"))
    for x, z, _ in torch_spots():
        for part in torch.values():
            copy = part.copy()
            copy.matrix_world = kit.prop_matrix(x, 0.0, z, 0.0) @ kit.Matrix.Translation(
                (0, 0, 1.30 if part.name.startswith("TorchFlame") else 0.0))
            extra.append(copy)
    gx, gy, gz = gate_position()
    for obj in kit.load_props("Portal.blend", ("PortalFrame", "PortalVeil")).values():
        obj.matrix_world = kit.prop_matrix(gx, gy, gz, GATE_YAW_DEGREES)
        extra.append(obj)
    sx, _, sz = stick_position()
    bpy.ops.mesh.primitive_cylinder_add(radius=0.3, depth=0.1, location=(sx, sz, 12.0))
    marker = bpy.context.active_object
    marker.data.materials.append(kit.material("DT_PreviewStick", (1.0, 0.45, 0.05, 1.0)))
    for c in list(marker.users_collection):
        c.objects.unlink(marker)
    extra.append(marker)
    kit.render_plan(path, COLLECTION, (0.0, CELL), 3.4 * CELL, extra, (0.0, 0.0), size=(900, 900))


# ----------------------------------------------------------------------------------------------- C++ header

def header_body(walls, prop_count, rooms, torches, well, gallery):
    body = kit.cpp_boxes(
        "WallBox", "kDungeonTest2Walls", walls,
        [f"Walls and corner posts (engine space, metres; {CELL:g} m cells, {WALL_HEIGHT:g} m walls, the hall's "
         f"{HALL_HEIGHT:g} m, {DOOR_WIDTH:g} m doors). The last {prop_count}",
         "are the ungated torch stands, the stairwell's pit (with its railing), the hall's upper floor (ground on its "
         "top,",
         "game::GroundHeight) and the exit gate's two pillars. Arrows stop at all of them (combat::ValidateArrowWalls)."])
    body += [
        "// Room interiors (inside the walls), for 'which room am I in' queries (XZ: the upper floor first, it lies",
        "// inside the hall).",
        f"inline constexpr std::array<RoomArea, {len(rooms)}> kDungeonTest2Rooms{{{{",
    ]
    body += [f'    {{"{name}", {kit.cpp_vec(lo)}, {kit.cpp_vec(hi)}}},' for name, lo, hi in rooms]
    body += [
        "}};",
        "",
        "// Puzzle torches (feet of each stand), lit by arrows: game::TorchPuzzle. Gated (1) = there only once the dart",
        "// gallery is cleared (no stand box for those: they stand in the middle of their rooms).",
        f"inline constexpr std::array<TorchSpot, {len(torches)}> kDungeonTest2Torches{{{{",
    ]
    body += [f"    {{{kit.cpp_vec((x, 0.0, z))}, {1 if gated else 0}}}," for x, z, gated in torches]
    gx, gy, gz = gate_position()
    (glo, ghi) = gallery
    gcx, gcz = cell_centre(room_cell(GALLERY_ROOM))
    body += [
        "}};",
        "",
        "// Stairwell up from DungeonTest3 (the arrival): first step's front edge middle at the pit's bottom, climb yaw.",
        "inline constexpr std::array<StairwellSpot, 1> kDungeonTest2Stairwells{{",
        f"    {{{kit.cpp_vec((well[0], -kit.WELL_DEPTH, well[1]))}, {math.radians(WELL_YAW_DEGREES):.6f}f}},",
        "}};",
        "",
        "// The ribbon stick on the hall's upper floor (game::Ribbon): the way up.",
        "inline constexpr std::array<StickSpot, 1> kDungeonTest2Sticks{{",
        f"    {{{kit.cpp_vec(stick_position())}}},",
        "}};",
        "",
        "// The exit gate on the upper floor, in front of the stick: threshold middle, opening yaw, destination map.",
        "inline constexpr std::array<ExitGateSpot, 1> kDungeonTest2ExitGates{{",
        f"    {{{kit.cpp_vec((gx, gy, gz))}, {math.radians(GATE_YAW_DEGREES):.6f}f, {GATE_EXIT_MAP}}},",
        "}};",
        "",
        "// The dart gallery (game::DartGallery): its area (the room), the boards' centre and facing (toward its door).",
        "inline constexpr std::array<DartGallerySpot, 1> kDungeonTest2DartGalleries{{",
        f"    {{{kit.cpp_vec(glo)}, {kit.cpp_vec(ghi)}, {kit.cpp_vec((gcx, 0.0, gcz))}, "
        f"{math.radians(GALLERY_YAW_DEGREES):.6f}f}},",
        "}};",
        "",
        "// The player starts at the origin (South), facing the hall.",
        f"inline constexpr float kDungeonTest2SpawnYaw = {math.radians(SPAWN_YAW_DEGREES):.6f}f;",
        "",
    ]
    return body


def main(argv):
    args = argv[argv.index("--") + 1:] if "--" in argv else []
    preview = args[args.index("--preview") + 1] if "--preview" in args else None

    collection = kit.rebuild_collection(COLLECTION)
    walls, posts, doors = wall_boxes()
    kit.box_object("DT_Walls", walls, kit.material("DT_Wall", WALL_COLOR), collection)
    kit.box_object("DT_Posts", posts, kit.material("DT_Post", POST_COLOR), collection)
    kit.box_object("DT_Thresholds", threshold_boxes(doors), kit.material("DT_Threshold", THRESHOLD_COLOR), collection)
    lintels = lintel_boxes(doors)
    if lintels:
        kit.box_object("DT_Lintels", lintels, kit.material("DT_Lintel", LINTEL_COLOR), collection)

    well = well_position()
    steps, pit, railing, opening, well_block = kit.stairwell_parts(well, WELL_YAW_DEGREES)
    kit.box_object("DT_WellSteps", steps, kit.material("DT_WellStep", WELL_STEP_COLOR), collection)
    kit.box_object("DT_WellPit", pit, kit.material("DT_WellPit", WELL_COLOR), collection)
    kit.box_object("DT_WellRailing", railing, kit.material("DT_WellRail", RAIL_COLOR), collection)

    upper_lo, upper_hi = upper_block()
    kit.box_object("DT_Upper_Body", [upper_block()], kit.material("DT_Upper_Body", UPPER_BODY_COLOR), collection)
    kit.box_object("DT_Upper_Floor",
                   [((upper_lo[0], UPPER_HEIGHT, upper_lo[2]),
                     (upper_hi[0], UPPER_HEIGHT + kit.FLOOR_HEIGHT, upper_hi[2]))],
                   kit.material("DT_Upper_Floor", UPPER_FLOOR_COLOR), collection)
    kit.box_object("DT_Upper_Trim", upper_trim(), kit.material("DT_Upper_Trim", TRIM_COLOR), collection)

    rooms = [("Upper", (upper_lo[0], UPPER_HEIGHT, upper_lo[2]), (upper_hi[0], HALL_HEIGHT, upper_hi[2]))]
    for name, cell, color, _, height in ROOMS:
        lo, hi = interior(cell, height)
        holes = [well_block] if name == WELL_ROOM else []
        kit.box_object(f"DT_{name}_Floor", kit.floor_with_holes(lo, hi, holes), kit.material(f"DT_{name}_Floor", color),
                       collection)
        rooms.append((name, lo, hi))
    kit.cut_ground([opening], CUTTERS)

    torches = torch_spots()
    props = ([torch_box(x, z) for x, z, gated in torches if not gated] + [well_block, upper_block()] +
             gate_pillars())
    all_walls = walls + posts + props

    kit.save_blend()
    kit.write_header(HEADER, SCRIPT, "DungeonTest2.blend",
                     header_body(all_walls, len(props), rooms, torches, well, gallery_area()))
    lo, hi = interior(room_cell(WELL_ROOM))
    print(f"[DungeonTest2] {len(ROOMS)} rooms, {len(doors)} doors ({len(lintels)} lintels), {len(torches)} torches "
          f"({sum(1 for t in torches if t[2])} gated), 1 stairwell, upper floor + stick + exit gate, dart gallery, "
          f"{len(all_walls)} collision boxes -> {HEADER}")
    print(f"[DungeonTest2] highest ground under the {WELL_ROOM} room: {kit.highest_ground(lo, hi):.3f} m "
          f"(the floor slab's top is {kit.FLOOR_HEIGHT} m)")
    if preview is not None:
        render_preview(preview)  # after the save: the preview objects never reach the .blend


main(sys.argv)
