"""Procedurally builds the arrow-impact effect (blue spark burst) into a fresh scene and saves it as HitSpark.blend.

The effect is played by the client (Client/src/Gameplay/HitSparkEffects.h) wherever an arrow's validated hit lands,
on regular enemies and on the Walpurgis boss alike (scaled to the target's hit capsule). Three parts are cooked on
their own (Client/CMakeLists.txt) so the engine can animate each one differently:

    SparkBurst : ~40 thin emissive needles radiating from the impact, sprayed back toward the archer
                 (grows out fast, then collapses)
    SparkCore  : a small star-shaped crystal flash at the impact point (pops, then shrinks away)
    SparkRing  : a thin shock ring around the flight axis (expands, then thins out)

Run headless (no open scene is touched):
    blender -b --factory-startup --python Tools/Soulgem/Assets/fx/author_hit_spark.py -- \
        --out Tools/Soulgem/Assets/fx/source/HitSpark.blend [--preview <png>]
or inside Blender (Scripting tab / MCP) with an empty file open, then save the .blend yourself.

Conventions (Blender space, meters, cooked with --pivot object --forward=-Y --scale 1), the same as Bow.blend:
    origin = the impact point; the arrow flew toward -Y (engine +Z), up = +Z (engine +Y).
    The needles spray mostly toward +Y, i.e. back out of the surface the arrow struck.
Materials are Emission shaders, so the cook marks them emissive (unlit, fog resistant). Colors are the sRGB hex
values divided by 255, as in author_bow_model.py (the client uses the cooked color as-is).
"""

import math
import random
import sys

import bmesh
import bpy
from mathutils import Vector

SEED = 7
NEEDLES_BACK = 30       # sprayed into the hemisphere toward +Y (back toward the archer)
NEEDLES_ALL = 10        # anywhere, so the burst does not look like a flat fan from the side
NEEDLE_LENGTH = (0.30, 0.85)
NEEDLE_WIDTH = (0.014, 0.032)
NEEDLE_START = 0.04     # needles start just off the impact point, the core covers the centre
NEEDLE_WIDEST = 0.28    # fraction of the length where the needle is widest

CORE_RADIUS = 0.13
CORE_POINTS = 8         # star points around the equator (plus the two poles)
RING_RADIUS = 0.32
RING_TUBE = 0.022
RING_SEGMENTS = 40
RING_SIDES = 6

ELECTRIC_BLUE = (0x3F / 255, 0xA9 / 255, 0xFF / 255, 1.0)  # #3FA9FF long needles
ICE_BLUE = (0x8F / 255, 0xD3 / 255, 0xFF / 255, 1.0)       # #8FD3FF mid needles
WHITE_BLUE = (0xE6 / 255, 0xF7 / 255, 0xFF / 255, 1.0)     # #E6F7FF short needles, the core
RING_BLUE = (0x4F / 255, 0xB6 / 255, 0xFF / 255, 1.0)      # #4FB6FF


def emission_material(name, color, strength=1.0):
    mat = bpy.data.materials.get(name) or bpy.data.materials.new(name)
    mat.use_nodes = True
    tree = mat.node_tree
    for node in list(tree.nodes):
        tree.nodes.remove(node)
    out = tree.nodes.new("ShaderNodeOutputMaterial")
    emission = tree.nodes.new("ShaderNodeEmission")
    emission.inputs["Color"].default_value = color
    emission.inputs["Strength"].default_value = strength
    tree.links.new(emission.outputs[0], out.inputs[0])
    mat.diffuse_color = color
    return mat


def replace_object(name, mesh):
    old = bpy.data.objects.get(name)
    if old is not None:
        old_mesh = old.data
        bpy.data.objects.remove(old)
        if old_mesh is not None and old_mesh.users == 0:
            bpy.data.meshes.remove(old_mesh)
    obj = bpy.data.objects.new(name, mesh)
    bpy.context.scene.collection.objects.link(obj)
    return obj


def finish(bm, name, materials):
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
    mesh = bpy.data.meshes.new(name)
    bm.to_mesh(mesh)
    bm.free()
    for mat in materials:
        mesh.materials.append(mat)
    return replace_object(name, mesh)


def perpendicular(axis):
    helper = Vector((0, 0, 1)) if abs(axis.z) < 0.9 else Vector((1, 0, 0))
    u = axis.cross(helper).normalized()
    return u, axis.cross(u).normalized()


def needle(bm, direction, length, width, mat_index, twist):
    """A thin four-sided bipyramid from just off the origin out to `length` along `direction`."""
    u, v = perpendicular(direction)
    c, s = math.cos(twist), math.sin(twist)
    u, v = u * c + v * s, v * c - u * s
    base = bm.verts.new(direction * NEEDLE_START)
    tip = bm.verts.new(direction * length)
    mid = direction * (NEEDLE_START + (length - NEEDLE_START) * NEEDLE_WIDEST)
    # Flattened cross-section (a blade, not a square), so it catches the eye from most angles.
    ring = [bm.verts.new(mid + u * width), bm.verts.new(mid + v * (width * 0.45)),
            bm.verts.new(mid - u * width), bm.verts.new(mid - v * (width * 0.45))]
    for k in range(4):
        a, b = ring[k], ring[(k + 1) % 4]
        bm.faces.new((base, b, a)).material_index = mat_index
        bm.faces.new((a, b, tip)).material_index = mat_index


def random_direction(rng, hemisphere):
    while True:
        d = Vector((rng.uniform(-1, 1), rng.uniform(-1, 1), rng.uniform(-1, 1)))
        if 0.05 < d.length_squared <= 1.0:
            d.normalize()
            if hemisphere:
                d.y = abs(d.y) * 1.6 + 0.15  # biased toward +Y: a cone opening back toward the archer
                d.normalize()
            return d


def build_burst():
    rng = random.Random(SEED)
    bm = bmesh.new()
    for i in range(NEEDLES_BACK + NEEDLES_ALL):
        direction = random_direction(rng, hemisphere=i < NEEDLES_BACK)
        t = rng.random()
        length = NEEDLE_LENGTH[0] + (NEEDLE_LENGTH[1] - NEEDLE_LENGTH[0]) * t
        width = NEEDLE_WIDTH[0] + (NEEDLE_WIDTH[1] - NEEDLE_WIDTH[0]) * rng.random()
        mat_index = 0 if t > 0.6 else (1 if t > 0.25 else 2)  # long = deep electric blue, short = near white
        needle(bm, direction, length, width, mat_index, rng.uniform(0, math.pi))
    return finish(bm, "SparkBurst", [emission_material("SparkElectric", ELECTRIC_BLUE),
                                     emission_material("SparkIce", ICE_BLUE),
                                     emission_material("SparkWhite", WHITE_BLUE)])


def build_core():
    """A star crystal: equator points alternating long/short, plus both poles, around a small centre."""
    bm = bmesh.new()
    top = bm.verts.new((0, 0, CORE_RADIUS * 1.3))
    bottom = bm.verts.new((0, 0, -CORE_RADIUS * 1.3))
    equator = []
    for k in range(CORE_POINTS * 2):
        a = math.pi * k / CORE_POINTS
        r = CORE_RADIUS * (1.25 if k % 2 == 0 else 0.45)
        equator.append(bm.verts.new((r * math.cos(a), r * math.sin(a), 0)))
    n = len(equator)
    for k in range(n):
        a, b = equator[k], equator[(k + 1) % n]
        bm.faces.new((a, b, top))
        bm.faces.new((b, a, bottom))
    return finish(bm, "SparkCore", [emission_material("SparkCoreWhite", WHITE_BLUE)])


def build_ring():
    """Torus in the XZ plane: around the flight axis (Y), facing the archer."""
    bm = bmesh.new()
    rows = []
    for i in range(RING_SEGMENTS):
        a = 2.0 * math.pi * i / RING_SEGMENTS
        radial = Vector((math.cos(a), 0, math.sin(a)))
        centre = radial * RING_RADIUS
        rows.append([bm.verts.new(centre + radial * (RING_TUBE * math.cos(b)) + Vector((0, RING_TUBE * math.sin(b), 0)))
                     for b in (2.0 * math.pi * j / RING_SIDES for j in range(RING_SIDES))])
    for i in range(RING_SEGMENTS):
        r0, r1 = rows[i], rows[(i + 1) % RING_SEGMENTS]
        for j in range(RING_SIDES):
            bm.faces.new((r0[j], r0[(j + 1) % RING_SIDES], r1[(j + 1) % RING_SIDES], r1[j]))
    bmesh.ops.triangulate(bm, faces=bm.faces)
    return finish(bm, "SparkRing", [emission_material("SparkRingBlue", RING_BLUE)])


def render_preview(path, objects):
    scene = bpy.context.scene
    world = scene.world or bpy.data.worlds.new("World")
    scene.world = world
    world.use_nodes = True
    background = next(n for n in world.node_tree.nodes if n.type == "BACKGROUND")
    background.inputs["Color"].default_value = (0.02, 0.025, 0.035, 1.0)
    cam_data = bpy.data.cameras.new("PreviewCam")
    cam = bpy.data.objects.new("PreviewCam", cam_data)
    scene.collection.objects.link(cam)
    cam.location = (1.6, 1.9, 0.9)  # from the archer's side, slightly above and off-axis
    direction = Vector((0, 0.15, 0)) - cam.location
    cam.rotation_euler = direction.to_track_quat("-Z", "Y").to_euler()
    scene.camera = cam
    for engine in ("BLENDER_EEVEE", "BLENDER_EEVEE_NEXT", "BLENDER_WORKBENCH"):
        try:
            scene.render.engine = engine
            break
        except TypeError:
            continue
    scene.view_settings.view_transform = "Standard"  # shows the colors as the engine draws them (no tone map)
    scene.render.resolution_x = 640
    scene.render.resolution_y = 480
    scene.render.filepath = path
    bpy.ops.render.render(write_still=True)
    bpy.data.objects.remove(cam)
    bpy.data.cameras.remove(cam_data)
    del objects


def main(argv):
    args = argv[argv.index("--") + 1:] if "--" in argv else []
    out = args[args.index("--out") + 1] if "--out" in args else None
    preview = args[args.index("--preview") + 1] if "--preview" in args else None

    if out is not None:  # headless: start from an empty scene
        for obj in list(bpy.data.objects):
            bpy.data.objects.remove(obj)
    parts = [build_burst(), build_core(), build_ring()]
    for obj in parts:
        print(f"built {obj.name}: {len(obj.data.vertices)} verts, {len(obj.data.polygons)} faces, "
              f"dims {tuple(round(d, 3) for d in obj.dimensions)}")
    if preview is not None:
        render_preview(preview, parts)
    if out is not None:
        bpy.ops.wm.save_as_mainfile(filepath=out)
        print(f"saved {out}")


main(sys.argv)
