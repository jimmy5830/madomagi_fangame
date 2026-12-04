"""Shared helpers of the dungeon map scripts (Maps/DungeonTest2/author_test2.py, Maps/DungeonTest3/author_test3.py).

Each map script describes its level as axis-aligned boxes in ENGINE space (+X right, +Y up, +Z forward; the maps cook
with --forward=+Y, so Blender (x, y, z) = engine (x, z, y)), builds them into the .blend's DT_Rooms collection and
writes the very same boxes as its C++ layout header, so what is drawn and what collides cannot drift apart.

Imported from inside Blender: the map scripts put this folder on sys.path first.
"""

import math
import os

import bmesh
import bpy
from mathutils import Matrix

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.normpath(os.path.join(HERE, "..", "..", "..", ".."))
LAYOUT_DIR = os.path.join(REPO, "Common", "include", "Common", "Game", "Maps")
PROPS = os.path.join(REPO, "Tools", "Soulgem", "Assets", "dungeon", "source")

# The exit stair (Assets/dungeon/author_upstair.py, Upstair.blend) and its pad, in stair space (x across, z up the
# climb from the first step's front edge, y up). = StairClimbTuning / author_upstair.
STEPS = 8
RISE = 0.3
RUN = 0.4
STAIR_HALF_WIDTH = 1.85      # = author_upstair OUTER_HALF
STAIR_DEPTH = 4.1            # = author_upstair DEPTH
STAIR_FRONT = -0.2           # the seal and the newel posts stand slightly in front of the first riser
STAIR_HEIGHT = 3.3           # side walls: landing (2.4) + rail (0.9)
PAD_NEAR = 0.1               # = author_upstair PAD_NEAR / PAD_FAR / PAD_HALF
PAD_FAR = 1.3
PAD_HALF_WIDTH = 1.5
PAD_TOP = 0.5                # the pad counts feet up to this height (a hop on it still leaves)

# A stairwell: the same flight sunk into the floor (game::StairwellSpot), climbed out of on arrival. Stair space as
# above with y = 0 at the room's floor; the first step's front edge is at the bottom, WELL_DEPTH down.
WELL_DEPTH = STEPS * RISE    # = StairwellTuning::kDepth
WELL_HALF = 1.5              # inner half width (the steps)
WELL_WALL = 0.25             # pit walls
WELL_BOTTOM = 1.4            # floor of the pit in front of the first step (she starts there)
WELL_TOP = (STEPS - 1) * RUN  # the last step is level with the room floor: the opening ends here
WELL_RAIL = 1.0              # railing round the opening (drawn)
WELL_BLOCK = 1.2             # its collision: above a jump's apex (1.03 m), so nobody lands on the opening
FLOOR_HEIGHT = 0.02          # coloured floor slabs, just above the arena ground (y = 0)


# ----------------------------------------------------------------------------------------------- stair space

def stair_to_world(origin, yaw_degrees, lx, lz):
    """Stair space (x across, z up the climb) -> engine (x, z): DirectX RotationY(yaw), then `origin` (x, z)."""
    yaw = math.radians(yaw_degrees)
    c, s = round(math.cos(yaw)), round(math.sin(yaw))  # multiples of 90 degrees keep the boxes axis-aligned
    return origin[0] + lx * c + lz * s, origin[1] - lx * s + lz * c


def stair_box(origin, yaw_degrees, x0, x1, z0, z1, y0, y1):
    """A stair-space box as an engine AABB ((x, y, z) min, max)."""
    corners = [stair_to_world(origin, yaw_degrees, x, z) for x in (x0, x1) for z in (z0, z1)]
    xs, zs = [c[0] for c in corners], [c[1] for c in corners]
    return (min(xs), y0, min(zs)), (max(xs), y1, max(zs))


def exit_stair_boxes(origin, floor_y, yaw_degrees):
    """(solid footprint, exit pad) of an exit stair whose first step's front edge is at `origin` (x, z), on a floor
    at height floor_y."""
    solid = stair_box(origin, yaw_degrees, -STAIR_HALF_WIDTH, STAIR_HALF_WIDTH, STAIR_FRONT, STAIR_DEPTH,
                      floor_y, floor_y + STAIR_HEIGHT)
    pad = stair_box(origin, yaw_degrees, -PAD_HALF_WIDTH, PAD_HALF_WIDTH, -PAD_FAR, -PAD_NEAR, floor_y,
                    floor_y + PAD_TOP)
    return solid, pad


def stairwell_parts(origin, yaw_degrees):
    """The pit of a stairwell whose first step's front edge is at `origin` (x, z), climbing along yaw up to a floor at
    y = 0. Returns lists of engine boxes: (steps, pit walls + bottom, railing, opening (the floor hole / ground cut),
    collision box)."""
    d = WELL_DEPTH
    box = lambda x0, x1, z0, z1, y0, y1: stair_box(origin, yaw_degrees, x0, x1, z0, z1, y0, y1)
    base = -d - 0.2
    steps = [box(-WELL_HALF, WELL_HALF, k * RUN, (k + 1) * RUN, base, -d + (k + 1) * RISE) for k in range(STEPS - 1)]
    back = -WELL_BOTTOM - WELL_WALL
    outer = WELL_HALF + WELL_WALL
    pit = [
        box(-WELL_HALF, WELL_HALF, -WELL_BOTTOM, 0.0, base, -d),                       # the bottom
        box(-outer, -WELL_HALF, back, WELL_TOP, base, FLOOR_HEIGHT),                     # side walls
        box(WELL_HALF, outer, back, WELL_TOP, base, FLOOR_HEIGHT),
        box(-outer, outer, back, -WELL_BOTTOM, base, FLOOR_HEIGHT),                      # back wall
        box(-WELL_HALF, WELL_HALF, WELL_TOP, STEPS * RUN, base, FLOOR_HEIGHT),           # the top step = floor
    ]
    # Railing on the three closed sides: posts at the corners and midway, a rail on top of them.
    post, rail_t = 0.07, 0.05
    rx = outer - 0.12
    rz0, rz1 = back + 0.12, WELL_TOP - 0.12
    posts = [(x, z) for x in (-rx, rx) for z in (rz0, (rz0 + rz1) * 0.5, rz1)] + [(0.0, rz0)]
    railing = [box(x - post, x + post, z - post, z + post, FLOOR_HEIGHT, WELL_RAIL) for x, z in posts]
    railing += [
        box(-rx - rail_t, -rx + rail_t, rz0 - rail_t, rz1 + rail_t, WELL_RAIL - 0.08, WELL_RAIL),
        box(rx - rail_t, rx + rail_t, rz0 - rail_t, rz1 + rail_t, WELL_RAIL - 0.08, WELL_RAIL),
        box(-rx - rail_t, rx + rail_t, rz0 - rail_t, rz0 + rail_t, WELL_RAIL - 0.08, WELL_RAIL),
        box(-rx - rail_t, -rx + rail_t, rz0, rz1, 0.45, 0.5),                            # mid rails
        box(rx - rail_t, rx + rail_t, rz0, rz1, 0.45, 0.5),
        box(-rx, rx, rz0 - rail_t, rz0 + rail_t, 0.45, 0.5),
    ]
    opening = box(-outer, outer, back, WELL_TOP, -d - 0.6, 6.0)
    block = box(-outer, outer, back, WELL_TOP, base, WELL_BLOCK)
    return steps, pit, railing, opening, block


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


def rebuild_collection(name):
    old = bpy.data.collections.get(name)
    if old is not None:
        for obj in list(old.objects):
            mesh = obj.data
            bpy.data.objects.remove(obj)
            if mesh is not None and mesh.users == 0:
                bpy.data.meshes.remove(mesh)
        bpy.data.collections.remove(old)
    collection = bpy.data.collections.new(name)
    bpy.context.scene.collection.children.link(collection)
    return collection


def floor_with_holes(lo, hi, holes):
    """A floor slab over the XZ rectangle lo..hi with rectangular holes cut out (holes given as engine boxes), as a
    set of boxes: split into strips along x at every hole edge, each strip cut along z."""
    xs = sorted({lo[0], hi[0], *[h[0][0] for h in holes], *[h[1][0] for h in holes]})
    xs = [x for x in xs if lo[0] <= x <= hi[0]]
    out = []
    for x0, x1 in zip(xs, xs[1:]):
        mid = (x0 + x1) * 0.5
        cuts = sorted((h[0][2], h[1][2]) for h in holes if h[0][0] < mid < h[1][0])
        z = lo[2]
        for z0, z1 in cuts:
            if z0 > z:
                out.append(((x0, 0.0, z), (x1, FLOOR_HEIGHT, z0)))
            z = max(z, z1)
        if z < hi[2]:
            out.append(((x0, 0.0, z), (x1, FLOOR_HEIGHT, hi[2])))
    return out


def cut_ground(openings, collection_name, objects=("RC_Ground", "RC_Rubble")):
    """Cuts the backdrop's ground (and rubble) open where a stairwell goes down: a cutter box per opening in its own
    collection (never cooked), and a Boolean DIFFERENCE modifier on each backdrop object, evaluated when cooked
    (soulgem_cook reads the evaluated mesh). Rerunnable: the cutters are rebuilt and the modifiers re-pointed."""
    cutters = rebuild_collection(collection_name)
    cutters.hide_render = True
    cutter = None
    if openings:
        cutter = box_object(collection_name + "_Box", openings, material("DT_Cutter", (1, 0, 1, 1)), cutters)
        cutter.display_type = "WIRE"
        cutter.hide_render = True
    for name in objects:
        obj = bpy.data.objects.get(name)
        if obj is None:
            continue
        mod = obj.modifiers.get("DT_StairwellCut")
        if cutter is None:
            if mod is not None:
                obj.modifiers.remove(mod)
            continue
        if mod is None:
            mod = obj.modifiers.new("DT_StairwellCut", "BOOLEAN")
        mod.operation = "DIFFERENCE"
        mod.object = cutter
        try:
            mod.solver = "EXACT"
        except TypeError:
            pass


def highest_ground(region_lo, region_hi, objects=("RC_Ground",)):
    """Highest evaluated vertex (engine y) of the backdrop ground inside an engine XZ rectangle: the floor slabs are
    only 2 cm thick, so ground above that pokes through them."""
    depsgraph = bpy.context.evaluated_depsgraph_get()
    top = -1e9
    for name in objects:
        obj = bpy.data.objects.get(name)
        if obj is None:
            continue
        evaluated = obj.evaluated_get(depsgraph)
        mesh = evaluated.to_mesh()
        world = obj.matrix_world
        for v in mesh.vertices:
            p = world @ v.co
            if region_lo[0] <= p.x <= region_hi[0] and region_lo[2] <= p.y <= region_hi[2]:
                top = max(top, p.z)
        evaluated.to_mesh_clear()
    return top


def save_blend():
    bpy.context.preferences.filepaths.save_version = 0  # no .blend1 backup next to the source
    bpy.ops.wm.save_mainfile()


# ----------------------------------------------------------------------------------------------- preview

def prop_matrix(x, y, z, yaw_degrees):
    """Places a prop (cooked --forward=-Y: engine = (-bx, bz, -by)) at engine (x, y, z) with engine yaw, expressed
    in a map's Blender space (cooked --forward=+Y: engine = (bx, bz, by))."""
    prop_to_engine = Matrix(((-1, 0, 0, 0), (0, 0, 1, 0), (0, -1, 0, 0), (0, 0, 0, 1)))
    c, s = math.cos(math.radians(yaw_degrees)), math.sin(math.radians(yaw_degrees))
    # DirectX RotationY on column vectors: x' = c x + s z, z' = -s x + c z.
    engine_place = Matrix(((c, 0, s, x), (0, 1, 0, y), (-s, 0, c, z), (0, 0, 0, 1)))
    engine_to_map = Matrix(((1, 0, 0, 0), (0, 0, 1, 0), (0, 1, 0, 0), (0, 0, 0, 1)))
    return engine_to_map @ engine_place @ prop_to_engine


def load_props(blend, names):
    """Appends the named objects of a prop .blend (unlinked); returns {name: object}."""
    with bpy.data.libraries.load(os.path.join(PROPS, blend)) as (src, dst):
        dst.objects = [n for n in src.objects if n in names]
    return {obj.name: obj for obj in dst.objects if obj is not None}


def render_plan(path, keep_collection, centre, scale, extra_objects, player_at, size=(900, 700)):
    """Top-down orthographic plan of `keep_collection` plus `extra_objects` (linked into a temporary collection), a
    blue disc at the player start (engine x, z). Call after saving: nothing of it reaches the .blend."""
    scene = bpy.context.scene
    for obj in scene.objects:
        if not any(c.name == keep_collection for c in obj.users_collection):
            obj.hide_render = True
    temp = bpy.data.collections.new("DT_Preview")
    scene.collection.children.link(temp)
    for obj in extra_objects:
        temp.objects.link(obj)
    bpy.ops.mesh.primitive_cylinder_add(radius=0.5, depth=0.1, location=(player_at[0], player_at[1], 12.0))
    player = bpy.context.active_object
    player.data.materials.append(material("DT_PreviewPlayer", (0.05, 0.25, 1.0, 1.0)))
    for c in list(player.users_collection):
        c.objects.unlink(player)
    temp.objects.link(player)

    cam_data = bpy.data.cameras.new("PlanCam")
    cam_data.type = "ORTHO"
    cam_data.ortho_scale = scale
    cam = bpy.data.objects.new("PlanCam", cam_data)
    temp.objects.link(cam)
    cam.location = (centre[0], centre[1], 60.0)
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
    scene.render.resolution_x, scene.render.resolution_y = size
    scene.render.filepath = path
    bpy.ops.render.render(write_still=True)


# ----------------------------------------------------------------------------------------------- C++ header

def cpp_vec(v):
    return "{" + ", ".join(f"{c:.3f}f" for c in v) + "}"


def cpp_boxes(type_name, var, boxes, comment):
    lines = [f"// {line}" for line in comment]
    lines.append(f"inline constexpr std::array<{type_name}, {len(boxes)}> {var}{{{{")
    lines += [f"    {{{cpp_vec(lo)}, {cpp_vec(hi)}}}," for lo, hi in boxes]
    lines += ["}};", ""]
    return lines


def write_header(path, script, blend, body):
    lines = [
        "#pragma once",
        "",
        f"// GENERATED by {script} - do not edit by hand.",
        f"// Edit the layout in that script and rerun it: it rebuilds {blend}'s DT_Rooms collection and this",
        "// file from the same numbers, so the drawn walls and the collision walls always match.",
        "",
        '#include "Common/Game/MapTypes.h"',
        "",
        "#include <array>",
        "",
        "namespace game::maps",
        "{",
        "",
    ] + body + ["} // namespace game::maps", ""]
    with open(path, "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(lines))
