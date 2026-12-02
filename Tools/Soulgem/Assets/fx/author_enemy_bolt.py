"""Procedurally builds Monster2's ranged attack, a glowing yellow ball, into a fresh scene and saves EnemyBolt.blend.

The room flies it (Common/Game/EnemyBolt.h: straight, 12 m/s, hit sphere kRadius) and the client draws it from the
replicated fire / hit packets (Client/src/Gameplay/EnemyBoltEffects.h). One object, cooked on its own
(Client/CMakeLists.txt):

    EnemyBolt : a white-hot yellow core in a corona of short amber spikes, girdled by a gold ring. The engine scales
                the core to the hit radius and rolls the ball as it flies, so the spikes and the ring show the spin.

Run headless (no open scene is touched):
    blender -b --factory-startup --python Tools/Soulgem/Assets/fx/author_enemy_bolt.py -- \
        --out Tools/Soulgem/Assets/fx/source/EnemyBolt.blend [--preview <png>]

Conventions (Blender space, cooked with --pivot object --forward=-Y --scale 1), like WalpLaser.blend:
    origin = the ball centre, authored at UNIT size: the core radius is CORE_RADIUS (0.6, EnemyBoltEffects::
    kAuthoredCoreRadius) and the spikes reach radius 1. Every piece is a closed solid (no single-sided planes), so
    the cooked winding check (--strict) passes. Materials are Emission shaders, so the cook marks them emissive
    (unlit, fog resistant). Colors are sRGB hex / 255.
"""

import math
import random
import sys

import bmesh
import bpy
from mathutils import Vector

SEED = 23

CORE_RADIUS = 0.6          # = EnemyBoltEffects::kAuthoredCoreRadius
SPIKES = 14
SPIKE_REACH = (0.86, 1.0)  # tip radius
SPIKE_WIDTH = (0.09, 0.13)
RING = (0.7, 0.78)         # equator ring inner / outer radius
RING_HALF_THICKNESS = 0.03
RING_SEGMENTS = 40

HOT_YELLOW = (0xFF / 255, 0xF2 / 255, 0x7A / 255, 1.0)  # #FFF27A core
AMBER = (0xFF / 255, 0xB3 / 255, 0x00 / 255, 1.0)       # #FFB300 corona spikes
GOLD = (0xF2 / 255, 0xC6 / 255, 0x18 / 255, 1.0)        # #F2C618 ring, Monster2's target-ring yellow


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


def sweep(bm, sections, mat_index, closed_loop=False):
    """Skins a list of equal-length vertex rings into a tube; caps both ends unless the sweep is a closed loop."""
    rows = [[bm.verts.new(p) for p in ring] for ring in sections]
    n = len(rows[0])
    count = len(rows) if closed_loop else len(rows) - 1
    for i in range(count):
        r0, r1 = rows[i], rows[(i + 1) % len(rows)]
        for j in range(n):
            bm.faces.new((r0[j], r0[(j + 1) % n], r1[(j + 1) % n], r1[j])).material_index = mat_index
    if not closed_loop:
        bm.faces.new(list(reversed(rows[0]))).material_index = mat_index
        bm.faces.new(rows[-1]).material_index = mat_index


def bipyramid(bm, base, tip, width, depth, mat_index, twist=0.0):
    """A four-sided crystal shard from `base` to `tip`, widest a quarter of the way."""
    axis = (tip - base).normalized()
    helper = Vector((0, 0, 1)) if abs(axis.z) < 0.9 else Vector((1, 0, 0))
    u = axis.cross(helper).normalized()
    v = axis.cross(u).normalized()
    c, s = math.cos(twist), math.sin(twist)
    u, v = u * c + v * s, v * c - u * s
    mid = base + (tip - base) * 0.28
    b = bm.verts.new(base)
    t = bm.verts.new(tip)
    ring = [bm.verts.new(mid + u * width), bm.verts.new(mid + v * depth),
            bm.verts.new(mid - u * width), bm.verts.new(mid - v * depth)]
    for k in range(4):
        r0, r1 = ring[k], ring[(k + 1) % 4]
        bm.faces.new((b, r1, r0)).material_index = mat_index
        bm.faces.new((r0, r1, t)).material_index = mat_index


def build_bolt():
    rng = random.Random(SEED)
    bm = bmesh.new()
    core = bmesh.ops.create_icosphere(bm, subdivisions=3, radius=CORE_RADIUS)
    for face in {f for v in core["verts"] for f in v.link_faces}:
        face.material_index = 0
    # Corona: short spikes along a Fibonacci sphere (evenly spread), jittered so the ball does not look machined.
    golden = math.pi * (3.0 - math.sqrt(5.0))
    for i in range(SPIKES):
        y = 1.0 - 2.0 * (i + 0.5) / SPIKES
        r = math.sqrt(max(0.0, 1.0 - y * y))
        a = golden * i + rng.uniform(-0.3, 0.3)
        d = Vector((r * math.cos(a), y, r * math.sin(a))).normalized()
        width = rng.uniform(*SPIKE_WIDTH)
        bipyramid(bm, d * (CORE_RADIUS * 0.75), d * rng.uniform(*SPIKE_REACH), width, width * 0.6, 1,
                  rng.uniform(0, math.pi))
    # Girdle: a flat ring with a rectangular cross-section around the equator.
    sections = []
    for i in range(RING_SEGMENTS):
        a = 2.0 * math.pi * i / RING_SEGMENTS
        c, s = math.cos(a), math.sin(a)
        inner, outer = RING
        sections.append([Vector((inner * c, inner * s, -RING_HALF_THICKNESS)),
                         Vector((outer * c, outer * s, -RING_HALF_THICKNESS)),
                         Vector((outer * c, outer * s, RING_HALF_THICKNESS)),
                         Vector((inner * c, inner * s, RING_HALF_THICKNESS))])
    sweep(bm, sections, 2, closed_loop=True)

    bmesh.ops.triangulate(bm, faces=bm.faces)
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
    mesh = bpy.data.meshes.new("EnemyBolt")
    bm.to_mesh(mesh)
    bm.free()
    for mat in (emission_material("BoltCore", HOT_YELLOW), emission_material("BoltSpike", AMBER),
                emission_material("BoltRing", GOLD)):
        mesh.materials.append(mat)
    old = bpy.data.objects.get("EnemyBolt")
    if old is not None:
        bpy.data.objects.remove(old)
    obj = bpy.data.objects.new("EnemyBolt", mesh)
    bpy.context.scene.collection.objects.link(obj)
    return obj


def render_preview(path, bolt):
    """The ball tilted as if rolling in flight, close up against a dark sky."""
    bolt.rotation_euler = (0.5, 0.3, 0.0)
    scene = bpy.context.scene
    world = scene.world or bpy.data.worlds.new("World")
    scene.world = world
    world.use_nodes = True
    background = next(n for n in world.node_tree.nodes if n.type == "BACKGROUND")
    background.inputs["Color"].default_value = (0.02, 0.025, 0.035, 1.0)
    cam_data = bpy.data.cameras.new("PreviewCam")
    cam = bpy.data.objects.new("PreviewCam", cam_data)
    scene.collection.objects.link(cam)
    cam.location = (2.6, -3.2, 1.6)
    cam.rotation_euler = (Vector((0.0, 0.0, 0.0)) - cam.location).to_track_quat("-Z", "Y").to_euler()
    scene.camera = cam
    for engine in ("BLENDER_EEVEE", "BLENDER_EEVEE_NEXT", "BLENDER_WORKBENCH"):
        try:
            scene.render.engine = engine
            break
        except TypeError:
            continue
    scene.view_settings.view_transform = "Standard"
    settings = scene.render.image_settings
    if hasattr(settings, "media_type"):
        settings.media_type = "IMAGE"
    settings.file_format = "PNG"
    scene.render.resolution_x = 480
    scene.render.resolution_y = 480
    scene.render.filepath = path
    bpy.ops.render.render(write_still=True)
    bpy.data.objects.remove(cam)
    bpy.data.cameras.remove(cam_data)
    bolt.rotation_euler = (0.0, 0.0, 0.0)  # back to the authored pose: the cook reads the object as it is saved


def main(argv):
    args = argv[argv.index("--") + 1:] if "--" in argv else []
    out = args[args.index("--out") + 1] if "--out" in args else None
    preview = args[args.index("--preview") + 1] if "--preview" in args else None

    if out is not None:  # headless: start from an empty scene
        for obj in list(bpy.data.objects):
            bpy.data.objects.remove(obj)
    bolt = build_bolt()
    print(f"built {bolt.name}: {len(bolt.data.vertices)} verts, {len(bolt.data.polygons)} faces, "
          f"dims {tuple(round(d, 3) for d in bolt.dimensions)}")
    if preview is not None:
        render_preview(preview, bolt)
    if out is not None:
        bpy.ops.wm.save_as_mainfile(filepath=out)
        print(f"saved {out}")


main(sys.argv)
