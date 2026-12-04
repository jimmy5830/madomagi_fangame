"""Procedurally builds the musket-impact effect (yellow spark burst) into a fresh scene and saves MusketSpark.blend.

Played by the client (Client/src/Gameplay/HitSparkEffects.h, SparkStyle::Musket) where one of Mami's musket shots
lands, and small at her muzzle when she fires. Unlike the arrow's frost burst (needles, crystal core, shock torus) it
reads as a hot metal strike: a four-point twinkle flash and a fan of short rays, with the engine adding a shower of
yellow sparks that arc down under gravity. Two parts, cooked on their own (Client/CMakeLists.txt):

    MusketSparkStar : a flat four-point twinkle (long points up/down/left/right, short ones on the diagonals)
                      facing the shooter, gold (the engine starts it white-hot; pops, turns 45 deg, gone)
    MusketSparkRays : twelve slim rays round the flight axis in the plane facing the shooter, alternating long
                      gold / short amber (flung outward, then thinned away)

Run headless (no open scene is touched):
    blender -b --factory-startup --python Tools/Soulgem/Assets/fx/author_musket_spark.py -- \
        --out Tools/Soulgem/Assets/fx/source/MusketSpark.blend [--preview <png>]

Conventions as HitSpark.blend (cooked with --pivot object --forward=-Y --scale 1): origin = the impact point, the
shot flew toward -Y (engine +Z), up = +Z (engine +Y); both parts lie in the XZ plane, facing back along +Y.
Materials are Emission shaders, so the cook marks them emissive. Colours are sRGB hex / 255.
"""

import math
import sys

import bmesh
import bpy
from mathutils import Vector

STAR_LONG = 0.36       # tip distance of the four main points
STAR_SHORT = 0.15      # ... of the four diagonal points
STAR_WAIST = 0.035     # half width between points
STAR_DEPTH = 0.03      # half thickness along the flight axis (a flat double pyramid)

RAYS = 12
RAY_START = 0.10       # rays begin off the centre (the star covers it)
RAY_LONG, RAY_SHORT = 0.46, 0.30
RAY_WIDTH = 0.022      # half width at the widest point
RAY_DEPTH = 0.008

GOLD = (0xFF / 255, 0xC8 / 255, 0x3A / 255, 1.0)       # #FFC83A star points, long rays
AMBER = (0xFF / 255, 0x9F / 255, 0x1C / 255, 1.0)      # #FF9F1C short rays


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
    bmesh.ops.triangulate(bm, faces=bm.faces)
    mesh = bpy.data.meshes.new(name)
    bm.to_mesh(mesh)
    bm.free()
    for mat in materials:
        mesh.materials.append(mat)
    return replace_object(name, mesh)


def in_plane(angle, radius):
    """A point in the XZ plane (facing the shooter along +Y)."""
    return Vector((radius * math.cos(angle), 0.0, radius * math.sin(angle)))


def build_star():
    """Eight points round the XZ plane (long on the axes, short on the diagonals) with a waist vertex between each
    pair, closed by a pole on each side of the plane. Gold."""
    bm = bmesh.new()
    front = bm.verts.new((0.0, STAR_DEPTH, 0.0))
    back = bm.verts.new((0.0, -STAR_DEPTH, 0.0))
    rim = []
    for k in range(8):
        a = math.pi * 0.25 * k + math.pi * 0.5  # first point straight up
        rim.append(bm.verts.new(in_plane(a, STAR_LONG if k % 2 == 0 else STAR_SHORT)))
        rim.append(bm.verts.new(in_plane(a + math.pi * 0.125, STAR_WAIST)))
    n = len(rim)
    for k in range(n):
        a, b = rim[k], rim[(k + 1) % n]
        bm.faces.new((a, b, front))
        bm.faces.new((b, a, back))
    return finish(bm, "MusketSparkStar", [emission_material("MusketSparkGold", GOLD)])


def build_rays():
    """Slim flat diamonds pointing out from the centre, alternating long (gold) and short (amber)."""
    bm = bmesh.new()
    for k in range(RAYS):
        a = 2.0 * math.pi * k / RAYS + math.pi / RAYS
        length = RAY_LONG if k % 2 == 0 else RAY_SHORT
        out = in_plane(a, 1.0)
        side = in_plane(a + math.pi * 0.5, 1.0)
        mid = out * (RAY_START + (length - RAY_START) * 0.3)
        base = bm.verts.new(out * RAY_START)
        tip = bm.verts.new(out * length)
        ring = [bm.verts.new(mid + side * RAY_WIDTH), bm.verts.new(mid + Vector((0.0, RAY_DEPTH, 0.0))),
                bm.verts.new(mid - side * RAY_WIDTH), bm.verts.new(mid - Vector((0.0, RAY_DEPTH, 0.0)))]
        mat = 0 if k % 2 == 0 else 1
        for j in range(4):
            p, q = ring[j], ring[(j + 1) % 4]
            bm.faces.new((base, q, p)).material_index = mat
            bm.faces.new((p, q, tip)).material_index = mat
    return finish(bm, "MusketSparkRays", [emission_material("MusketRayGold", GOLD),
                                          emission_material("MusketRayAmber", AMBER)])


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
    cam.location = (0.6, 2.2, 0.5)  # from the shooter's side, a little off-axis
    cam.rotation_euler = (Vector((0.0, 0.0, 0.0)) - cam.location).to_track_quat("-Z", "Y").to_euler()
    scene.camera = cam
    for engine in ("BLENDER_EEVEE", "BLENDER_EEVEE_NEXT", "BLENDER_WORKBENCH"):
        try:
            scene.render.engine = engine
            break
        except TypeError:
            continue
    scene.view_settings.view_transform = "Standard"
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
    parts = [build_star(), build_rays()]
    for obj in parts:
        print(f"built {obj.name}: {len(obj.data.vertices)} verts, {len(obj.data.polygons)} faces, "
              f"dims {tuple(round(d, 3) for d in obj.dimensions)}")
    if preview is not None:
        render_preview(preview, parts)
    if out is not None:
        bpy.ops.wm.save_as_mainfile(filepath=out)
        print(f"saved {out}")


main(sys.argv)
