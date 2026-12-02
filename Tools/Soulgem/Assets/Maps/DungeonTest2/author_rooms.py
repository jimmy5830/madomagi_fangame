"""DungeonTest2: the torch-puzzle dungeon, four rooms in a T on top of the Test map backdrop.

Run inside Blender on DungeonTest2.blend (headless is fine):

    blender -b --factory-startup DungeonTest2.blend --python author_rooms.py [-- --preview <png>]

It (re)builds the DT_Rooms collection and saves the .blend, then writes the SAME boxes as the C++ collision table
Common/include/Common/Game/Maps/DungeonTest2Layout.h. This script is the single source of the layout: edit the
numbers here and rerun it, never the generated header, so what you see and what you collide with cannot drift apart.
--preview also renders a top-down plan of the rooms with the torches, the stair and the player's start drawn in.

Layout (engine space: +X right, +Y up, +Z forward = "up" on the plan; the map cooks with --forward=+Y, so Blender
(x, y, z) = engine (x, z, y)). Rooms sit on a grid of CELL x CELL m cells; walls run along the cell edges, and a
DOOR_WIDTH m door opens in every wall two rooms share. The outside walls are closed: the dungeon is sealed.

                    +-----------+
                    |   North   |      Start  (0, 0): the player starts in its middle (the origin); the exit stair
                    |     T     |                     stands against its south wall, climbing south, its lime
        +-----------+--- ---+---+-----------+         pad facing the room (Assets/dungeon/author_upstair.py)
        |   West    |       |   |   East    |      North / West / East: a puzzle torch in the middle of each
        |     T     ]  Start  [   |     T     |                     (Assets/dungeon/author_torch.py, TorchPuzzle)
        +-----------+--[=]------+-----------+
                        stair                    Every torch lit -> the stair unseals -> its pad leads to Test.

Arrows stop at walls (combat::ValidateArrowWalls), so each torch has to be shot from inside its room or through its
door: the puzzle cannot be solved from the start room through the walls.
"""

import math
import os
import sys

import bmesh
import bpy
from mathutils import Matrix, Vector

CELL = 14.0             # m, room pitch: walls on the cell edges
WALL_THICKNESS = 0.5    # centred on the cell edge
WALL_HEIGHT = 4.0
DOOR_WIDTH = 3.0
FLOOR_HEIGHT = 0.02     # coloured floor slab, just above the arena ground (y = 0)

WALL_COLOR = (0.42, 0.40, 0.37, 1.0)
POST_COLOR = (0.30, 0.29, 0.28, 1.0)
THRESHOLD_COLOR = (0.26, 0.25, 0.24, 1.0)

# name, cell (column = engine x / CELL, row = engine z / CELL), floor colour (linear), holds a torch
ROOMS = (
    ("Start", (0, 0), (0.20, 0.20, 0.22, 1.0), False),
    ("North", (0, 1), (0.10, 0.17, 0.28, 1.0), True),
    ("West", (-1, 0), (0.10, 0.17, 0.28, 1.0), True),
    ("East", (1, 0), (0.10, 0.17, 0.28, 1.0), True),
)

# Puzzle torches stand in the middle of their rooms. Stand box = TorchTuning (Common/Game/TorchPuzzle.h).
TORCH_FOOTPRINT_HALF = 0.35  # = TorchTuning::kFootprintHalf
TORCH_HEIGHT = 1.46          # = TorchTuning::kStandHeight

# Exit stair (Upstair.blend): in the Start room, its landing against the south wall, climbing south (yaw 180).
STAIR_ROOM = "Start"
STAIR_YAW_DEGREES = 180
STAIR_HALF_WIDTH = 1.85      # = author_upstair OUTER_HALF
STAIR_DEPTH = 4.1            # = author_upstair DEPTH
STAIR_FRONT = -0.2           # the seal and the newel posts stand slightly in front of the first riser
STAIR_HEIGHT = 3.3           # side walls: landing (2.4) + rail (0.9)
PAD_NEAR = 0.1               # = author_upstair PAD_NEAR / PAD_FAR / PAD_HALF
PAD_FAR = 1.3
PAD_HALF_WIDTH = 1.5
PAD_TOP = 0.5                # the pad counts feet up to this height (a hop on it still leaves)
STAIR_EXIT_MAP = 0           # game::MapId::Test

COLLECTION = "DT_Rooms"
HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.normpath(os.path.join(HERE, "..", "..", "..", "..", ".."))
HEADER = os.path.join(REPO, "Common", "include", "Common", "Game", "Maps", "DungeonTest2Layout.h")
PROPS = os.path.join(REPO, "Tools", "Soulgem", "Assets", "dungeon", "source")


# ----------------------------------------------------------------------------------------------- layout

def cell_bounds(cell):
    """Engine (x0, x1, z0, z1) of a cell's edges (wall centre lines)."""
    col, row = cell
    return (col - 0.5) * CELL, (col + 0.5) * CELL, (row - 0.5) * CELL, (row + 0.5) * CELL


def interior(cell):
    """Engine AABB of a room's floor inside its walls."""
    x0, x1, z0, z1 = cell_bounds(cell)
    h = WALL_THICKNESS * 0.5
    return (x0 + h, 0.0, z0 + h), (x1 - h, WALL_HEIGHT, z1 - h)


def cell_centre(cell):
    return cell[0] * CELL, cell[1] * CELL


def edges():
    """Every cell edge some room has, once: (axis, fixed coordinate, lo, hi, is_door).

    axis 'x' = the edge runs along X at z = fixed; 'z' = along Z at x = fixed. A door opens where both sides are rooms."""
    cells = {cell for _, cell, _, _ in ROOMS}
    found = {}
    for cell in cells:
        col, row = cell
        x0, x1, z0, z1 = cell_bounds(cell)
        for key, neighbour, edge in (
                (("x", z0), (col, row - 1), ("x", z0, x0, x1)),
                (("x", z1), (col, row + 1), ("x", z1, x0, x1)),
                (("z", x0), (col - 1, row), ("z", x0, z0, z1)),
                (("z", x1), (col + 1, row), ("z", x1, z0, z1))):
            span = (key, edge[2])
            found[span] = (*edge, neighbour in cells)
    return sorted(found.values())


def wall_boxes():
    """Wall segments between the corner posts (doors cut out of shared walls), and the corner posts themselves.

    Segments stop half a wall short of each grid vertex, where one post stands, so no two boxes overlap (overlapping
    coplanar faces would flicker)."""
    h = WALL_THICKNESS * 0.5
    walls, posts, doors = [], set(), []
    for axis, fixed, lo, hi, is_door in edges():
        spans = [(lo + h, hi - h)]
        if is_door:
            mid = (lo + hi) * 0.5
            spans = [(lo + h, mid - DOOR_WIDTH * 0.5), (mid + DOOR_WIDTH * 0.5, hi - h)]
            doors.append((axis, fixed, mid))
        for a, b in spans:
            if axis == "x":
                walls.append(((a, 0.0, fixed - h), (b, WALL_HEIGHT, fixed + h)))
            else:
                walls.append(((fixed - h, 0.0, a), (fixed + h, WALL_HEIGHT, b)))
        for end in (lo, hi):
            posts.add((end, fixed) if axis == "x" else (fixed, end))
    post_boxes = [((x - h, 0.0, z - h), (x + h, WALL_HEIGHT, z + h)) for x, z in sorted(posts)]
    return walls, post_boxes, doors


def threshold_boxes(doors):
    """Floor slabs in the door gaps, so the floor runs through from room to room."""
    h = WALL_THICKNESS * 0.5
    w = DOOR_WIDTH * 0.5
    out = []
    for axis, fixed, mid in doors:
        if axis == "x":
            out.append(((mid - w, 0.0, fixed - h), (mid + w, FLOOR_HEIGHT, fixed + h)))
        else:
            out.append(((fixed - h, 0.0, mid - w), (fixed + h, FLOOR_HEIGHT, mid + w)))
    return out


def torch_spots():
    return [cell_centre(cell) for _, cell, _, torch in ROOMS if torch]


def torch_box(x, z):
    h = TORCH_FOOTPRINT_HALF
    return (x - h, 0.0, z - h), (x + h, TORCH_HEIGHT, z + h)


def stair_position():
    """Middle of the first step's front edge: the landing's back touches the room's south wall."""
    cell = next(c for name, c, _, _ in ROOMS if name == STAIR_ROOM)
    lo, _ = interior(cell)
    return cell_centre(cell)[0], lo[2] + STAIR_DEPTH


def stair_local_to_world(lx, lz):
    """Stair space (x across, z up the climb) -> engine (x, z), DirectX RotationY(yaw) then the stair position."""
    sx, sz = stair_position()
    yaw = math.radians(STAIR_YAW_DEGREES)
    c, s = round(math.cos(yaw)), round(math.sin(yaw))  # multiples of 90 degrees keep the boxes axis-aligned
    return sx + lx * c + lz * s, sz - lx * s + lz * c


def stair_box(x0, x1, z0, z1, y0, y1):
    """A stair-space box as an engine AABB."""
    corners = [stair_local_to_world(x, z) for x in (x0, x1) for z in (z0, z1)]
    xs, zs = [c[0] for c in corners], [c[1] for c in corners]
    return (min(xs), y0, min(zs)), (max(xs), y1, max(zs))


# ----------------------------------------------------------------------------------------------- Blender

def material(name, color):
    mat = bpy.data.materials.get(name) or bpy.data.materials.new(name)
    mat.use_nodes = True
    bsdf = next(n for n in mat.node_tree.nodes if n.type == "BSDF_PRINCIPLED")
    {s.identifier: s for s in bsdf.inputs}["Base Color"].default_value = color
    mat.diffuse_color = color
    return mat


def box_object(name, boxes, mat, collection):
    """One mesh object holding axis-aligned boxes given in ENGINE space."""
    bm = bmesh.new()
    for lo, hi in boxes:
        # engine (x, y, z) -> Blender (x, z, y)
        bmin = (lo[0], lo[2], lo[1])
        bmax = (hi[0], hi[2], hi[1])
        cube = bmesh.ops.create_cube(bm, size=1.0)
        for v in cube["verts"]:
            v.co.x = bmin[0] if v.co.x < 0 else bmax[0]
            v.co.y = bmin[1] if v.co.y < 0 else bmax[1]
            v.co.z = bmin[2] if v.co.z < 0 else bmax[2]
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
    mesh = bpy.data.meshes.new(name)
    bm.to_mesh(mesh)
    bm.free()
    mesh.materials.append(mat)
    obj = bpy.data.objects.new(name, mesh)
    collection.objects.link(obj)
    return obj


def rebuild_collection():
    old = bpy.data.collections.get(COLLECTION)
    if old is not None:
        for obj in list(old.objects):
            mesh = obj.data
            bpy.data.objects.remove(obj)
            if mesh is not None and mesh.users == 0:
                bpy.data.meshes.remove(mesh)
        bpy.data.collections.remove(old)
    collection = bpy.data.collections.new(COLLECTION)
    bpy.context.scene.collection.children.link(collection)
    return collection


# ----------------------------------------------------------------------------------------------- preview

def prop_matrix(x, z, yaw_degrees):
    """Places a prop (cooked --forward=-Y: engine = (-bx, bz, -by)) at engine (x, 0, z) with engine yaw, expressed
    in this map's Blender space (cooked --forward=+Y: engine = (bx, bz, by))."""
    prop_to_engine = Matrix(((-1, 0, 0, 0), (0, 0, 1, 0), (0, -1, 0, 0), (0, 0, 0, 1)))
    c, s = math.cos(math.radians(yaw_degrees)), math.sin(math.radians(yaw_degrees))
    # DirectX RotationY on column vectors: x' = c x + s z, z' = -s x + c z.
    engine_place = Matrix(((c, 0, s, x), (0, 1, 0, 0), (-s, 0, c, z), (0, 0, 0, 1)))
    engine_to_map = Matrix(((1, 0, 0, 0), (0, 0, 1, 0), (0, 1, 0, 0), (0, 0, 0, 1)))
    return engine_to_map @ engine_place @ prop_to_engine


def render_preview(path):
    """Top-down plan: DT_Rooms only, the props placed as the engine places them, a blue disc at the player start."""
    scene = bpy.context.scene
    hidden = []
    for obj in scene.objects:
        if not any(c.name == COLLECTION for c in obj.users_collection) and not obj.hide_render:
            obj.hide_render = True
            hidden.append(obj)
    temp = bpy.data.collections.new("DT_Preview")
    scene.collection.children.link(temp)
    with bpy.data.libraries.load(os.path.join(PROPS, "Torch.blend")) as (src, dst):
        dst.objects = [n for n in src.objects if n in ("TorchStand", "TorchFlame")]
    with bpy.data.libraries.load(os.path.join(PROPS, "Upstair.blend")) as (src, dst):
        dst.objects = [n for n in src.objects if n in ("Upstair", "UpstairGlow", "UpstairSeal")]
    library = {obj.name: obj for obj in dst.objects}
    torch_parts = [o for o in bpy.data.objects if o.name in ("TorchStand", "TorchFlame") and o.users == 0]
    for x, z in torch_spots():
        for part in torch_parts:
            copy = part.copy()
            copy.matrix_world = prop_matrix(x, z, 0.0) @ Matrix.Translation(
                (0, 0, 1.30 if part.name.startswith("TorchFlame") else 0.0))
            temp.objects.link(copy)
    sx, sz = stair_position()
    for name in ("Upstair", "UpstairGlow", "UpstairSeal"):
        obj = library.get(name)
        if obj is not None:
            obj.matrix_world = prop_matrix(sx, sz, STAIR_YAW_DEGREES)
            temp.objects.link(obj)
    bpy.ops.mesh.primitive_cylinder_add(radius=0.5, depth=0.1, location=(0.0, 0.0, 4.5))
    player = bpy.context.active_object
    player.data.materials.append(material("DT_PreviewPlayer", (0.05, 0.25, 1.0, 1.0)))
    for c in list(player.users_collection):
        c.objects.unlink(player)
    temp.objects.link(player)

    cam_data = bpy.data.cameras.new("PlanCam")
    cam_data.type = "ORTHO"
    cam_data.ortho_scale = 3.2 * CELL
    cam = bpy.data.objects.new("PlanCam", cam_data)
    temp.objects.link(cam)
    cam.location = (0.0, 0.5 * CELL, 60.0)
    scene.camera = cam
    try:
        scene.render.engine = "BLENDER_WORKBENCH"
    except TypeError:
        pass
    shading = scene.display.shading
    shading.light = "STUDIO"
    shading.color_type = "MATERIAL"
    scene.view_settings.view_transform = "Standard"
    settings = scene.render.image_settings
    if hasattr(settings, "media_type"):
        settings.media_type = "IMAGE"
    settings.file_format = "PNG"
    scene.render.resolution_x = 900
    scene.render.resolution_y = 700
    scene.render.filepath = path
    bpy.ops.render.render(write_still=True)


# ----------------------------------------------------------------------------------------------- C++ header

def cpp_vec(v):
    return "{" + ", ".join(f"{c:.3f}f" for c in v) + "}"


def write_header(walls, prop_count, rooms, torches, stair, pad):
    lines = [
        "#pragma once",
        "",
        "// GENERATED by Tools/Soulgem/Assets/Maps/DungeonTest2/author_rooms.py - do not edit by hand.",
        "// Edit the layout in that script and rerun it: it rebuilds DungeonTest2.blend's DT_Rooms collection and this",
        "// file from the same numbers, so the drawn walls and the collision walls always match.",
        "",
        '#include "Common/Game/MapTypes.h"',
        "",
        "#include <array>",
        "",
        "namespace game::maps",
        "{",
        "",
        f"// Walls and corner posts (engine space, metres; {CELL:g} m cells, {WALL_HEIGHT:g} m walls, {DOOR_WIDTH:g} m doors). "
        f"The last {prop_count}",
        "// are the torch stands and the exit stair. Arrows stop at all of them (combat::ValidateArrowWalls).",
        f"inline constexpr std::array<WallBox, {len(walls)}> kDungeonTest2Walls{{{{",
    ]
    lines += [f"    {{{cpp_vec(lo)}, {cpp_vec(hi)}}}," for lo, hi in walls]
    lines += [
        "}};",
        "",
        "// Room interiors (inside the walls), for 'which room am I in' queries.",
        f"inline constexpr std::array<RoomArea, {len(rooms)}> kDungeonTest2Rooms{{{{",
    ]
    lines += [f'    {{"{name}", {cpp_vec(lo)}, {cpp_vec(hi)}}},' for name, lo, hi in rooms]
    lines += [
        "}};",
        "",
        "// Puzzle torches (feet of each stand), lit by arrows: game::TorchPuzzle. Their stands are walls above.",
        f"inline constexpr std::array<TorchSpot, {len(torches)}> kDungeonTest2Torches{{{{",
    ]
    lines += [f"    {{{cpp_vec((x, 0.0, z))}}}," for x, z in torches]
    pad_lo, pad_hi = pad
    lines += [
        "}};",
        "",
        "// Exit stair: first step's front edge middle, climb yaw, exit pad, destination map (game::MapId).",
        "inline constexpr std::array<StairSpot, 1> kDungeonTest2Stairs{{",
        f"    {{{cpp_vec((stair[0], 0.0, stair[1]))}, {math.radians(STAIR_YAW_DEGREES):.6f}f, {cpp_vec(pad_lo)}, "
        f"{cpp_vec(pad_hi)}, {STAIR_EXIT_MAP}}},",
        "}};",
        "",
        "} // namespace game::maps",
        "",
    ]
    os.makedirs(os.path.dirname(HEADER), exist_ok=True)
    with open(HEADER, "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(lines))


def main(argv):
    args = argv[argv.index("--") + 1:] if "--" in argv else []
    preview = args[args.index("--preview") + 1] if "--preview" in args else None

    collection = rebuild_collection()
    walls, posts, doors = wall_boxes()
    box_object("DT_Walls", walls, material("DT_Wall", WALL_COLOR), collection)
    box_object("DT_Posts", posts, material("DT_Post", POST_COLOR), collection)
    box_object("DT_Thresholds", threshold_boxes(doors), material("DT_Threshold", THRESHOLD_COLOR), collection)
    rooms = []
    for name, cell, color, _ in ROOMS:
        lo, hi = interior(cell)
        box_object(f"DT_{name}_Floor", [(lo, (hi[0], FLOOR_HEIGHT, hi[2]))], material(f"DT_{name}_Floor", color),
                   collection)
        rooms.append((name, lo, hi))

    torches = torch_spots()
    props = [torch_box(x, z) for x, z in torches]
    props.append(stair_box(-STAIR_HALF_WIDTH, STAIR_HALF_WIDTH, STAIR_FRONT, STAIR_DEPTH, 0.0, STAIR_HEIGHT))
    pad = stair_box(-PAD_HALF_WIDTH, PAD_HALF_WIDTH, -PAD_FAR, -PAD_NEAR, 0.0, PAD_TOP)
    all_walls = walls + posts + props

    bpy.context.preferences.filepaths.save_version = 0  # no DungeonTest2.blend1 backup next to the source
    bpy.ops.wm.save_mainfile()
    write_header(all_walls, len(props), rooms, torches, stair_position(), pad)
    print(f"[DungeonTest2] {len(ROOMS)} rooms, {len(doors)} doors, {len(torches)} torches, 1 stair, "
          f"{len(all_walls)} collision boxes -> {HEADER}")
    if preview is not None:
        render_preview(preview)  # after the save: the preview objects never reach the .blend


main(sys.argv)
