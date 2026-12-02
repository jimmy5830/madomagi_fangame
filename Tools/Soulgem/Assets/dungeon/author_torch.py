"""Procedurally builds the dungeon puzzle torch (a frost brazier) and its blue flame, and saves Torch.blend.

The puzzle (Common/Game/TorchPuzzle.h) places torches from the map's layout table; an arrow that strikes one lights
it, and when every torch of the map burns the stair seal breaks (Client/src/Gameplay/DungeonProps.h draws both
states). Two objects, cooked on their own (Client/CMakeLists.txt):

    TorchStand : stepped stone plinth with frost crystals at its feet, an octagonal column banded by a pale ice rune
                 ring, and a black iron brazier bowl holding cold coals, four claws rising from its rim. Lit (Principled).
    TorchFlame : the blue fire the arrow kindles: a white-blue core bulb ringed by twisted tongues that alternate
                 cyan and deep blue, plus a few loose tongues above. Emissive. Authored with its ORIGIN AT THE FLAME
                 BASE and drawn at TorchTuning::kFlameBaseHeight above the torch's feet, so the engine can grow it
                 from the coals on ignition and flicker it (scale) without touching the stand.

Run headless (no open scene is touched):
    blender -b --factory-startup --python Tools/Soulgem/Assets/dungeon/author_torch.py -- \
        --out Tools/Soulgem/Assets/dungeon/source/Torch.blend [--preview <png>]

Conventions (Blender space, metres, cooked with --pivot object --forward=-Y --scale 1): origin = the stand's feet,
centred. Every piece is a closed solid, so the cooked winding check (--strict) passes. Colors are sRGB hex / 255.
The numbers marked "= TorchTuning" must match Common/include/Common/Game/TorchPuzzle.h.
"""

import math
import random
import sys

import bmesh
import bpy
from mathutils import Matrix, Vector

SEED = 41

FLAME_BASE_Z = 1.30   # = TorchTuning::kFlameBaseHeight: the coal bed inside the bowl
BOWL_RIM_Z = 1.46     # = TorchTuning::kStandHeight: the top of the stand (collision box height)
PLINTH_HALF = 0.35    # = TorchTuning::kFootprintHalf: half width of the bottom plinth (collision box)
FLAME_HEIGHT = 1.0    # the tallest tongue, flame space (engine flickers it around this)

STONE = (0x6E / 255, 0x6C / 255, 0x72 / 255, 1.0)      # #6E6C72 cool grey stone
STONE_DARK = (0x4A / 255, 0x49 / 255, 0x50 / 255, 1.0)  # #4A4950 plinth
IRON = (0x22 / 255, 0x23 / 255, 0x28 / 255, 1.0)        # #222328 blackened iron
COAL = (0x14 / 255, 0x16 / 255, 0x1C / 255, 1.0)        # #14161C cold coals
RUNE_ICE = (0x9C / 255, 0xD6 / 255, 0xF0 / 255, 1.0)    # #9CD6F0 frosted rune band
FROST = (0xC8 / 255, 0xEC / 255, 0xFA / 255, 1.0)       # #C8ECFA frost crystals at the feet

FLAME_CORE = (0xEA / 255, 0xF8 / 255, 0xFF / 255, 1.0)  # #EAF8FF white-blue core
FLAME_CYAN = (0x5C / 255, 0xD8 / 255, 0xFF / 255, 1.0)  # #5CD8FF
FLAME_BLUE = (0x2F / 255, 0x6E / 255, 0xFF / 255, 1.0)  # #2F6EFF deep blue


# ----------------------------------------------------------------------------------------------- materials

def lit_material(name, color, roughness=0.8, metallic=0.0):
    mat = bpy.data.materials.get(name) or bpy.data.materials.new(name)
    mat.use_nodes = True
    bsdf = next(n for n in mat.node_tree.nodes if n.type == "BSDF_PRINCIPLED")
    inputs = {s.identifier: s for s in bsdf.inputs}
    inputs["Base Color"].default_value = color
    inputs["Roughness"].default_value = roughness
    inputs["Metallic"].default_value = metallic
    mat.diffuse_color = color
    return mat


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


# ----------------------------------------------------------------------------------------------- solids

def lathe(bm, profile, segments, mat_index, center=(0.0, 0.0)):
    """Revolves a (radius, z) profile about the vertical axis through `center` into a closed solid.

    The profile runs from one point on the axis (radius 0) to another: those become poles, every other point a ring,
    so the result is watertight. Use `segments` 8 for an octagonal column."""
    cx, cy = center
    rows = []
    for r, z in profile:
        if r <= 1e-6:
            rows.append(bm.verts.new((cx, cy, z)))
        else:
            rows.append([bm.verts.new((cx + r * math.cos(2 * math.pi * k / segments + math.pi / segments),
                                       cy + r * math.sin(2 * math.pi * k / segments + math.pi / segments), z))
                         for k in range(segments)])
    for a, b in zip(rows, rows[1:]):
        if isinstance(a, list) and isinstance(b, list):
            for k in range(segments):
                k1 = (k + 1) % segments
                bm.faces.new((a[k], a[k1], b[k1], b[k])).material_index = mat_index
        elif isinstance(a, list):
            for k in range(segments):
                bm.faces.new((a[k], a[(k + 1) % segments], b)).material_index = mat_index
        else:
            for k in range(segments):
                bm.faces.new((a, b[(k + 1) % segments], b[k])).material_index = mat_index


def box(bm, lo, hi, mat_index):
    cube = bmesh.ops.create_cube(bm, size=1.0)
    for v in cube["verts"]:
        v.co = Vector((lo[0] if v.co.x < 0 else hi[0], lo[1] if v.co.y < 0 else hi[1], lo[2] if v.co.z < 0 else hi[2]))
    for f in {f for v in cube["verts"] for f in v.link_faces}:
        f.material_index = mat_index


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


def tongue(bm, base, height, width, lean, twist, mat_index, flat=0.5, rings=10, sides=8):
    """One flame tongue: a teardrop swept up a curved spine, flattened (`flat` = depth / width) and twisted.

    The spine rises `height` from `base` and bends by `lean` (a horizontal Vector, reached at the tip, quadratic),
    so tongues curl outward like fire. Poles at the base and the tip close the solid."""
    bottom = bm.verts.new(base)
    rows = [bottom]
    for i in range(1, rings):
        t = i / rings
        centre = base + Vector((0, 0, height * t)) + lean * (t * t)
        # Teardrop t^0.55 (1-t)^1.1, normalized: fattest a third of the way up (t = 0.55 / 1.65), a sharp tip.
        peak = (1 / 3) ** 0.55 * (2 / 3) ** 1.1
        r = max(width * t ** 0.55 * (1.0 - t) ** 1.1 / peak, 0.004)
        angle = twist * t
        ring = []
        for k in range(sides):
            a = 2 * math.pi * k / sides
            x, y = math.cos(a) * r, math.sin(a) * r * flat
            ring.append(bm.verts.new(centre + Vector((x * math.cos(angle) - y * math.sin(angle),
                                                      x * math.sin(angle) + y * math.cos(angle), 0.0))))
        rows.append(ring)
    tip = bm.verts.new(base + Vector((0, 0, height)) + lean)
    rows.append(tip)
    for a, b in zip(rows, rows[1:]):
        if isinstance(a, list) and isinstance(b, list):
            for k in range(sides):
                k1 = (k + 1) % sides
                bm.faces.new((a[k], a[k1], b[k1], b[k])).material_index = mat_index
        elif isinstance(a, list):
            for k in range(sides):
                bm.faces.new((a[k], a[(k + 1) % sides], b)).material_index = mat_index
        else:
            for k in range(sides):
                bm.faces.new((a, b[(k + 1) % sides], b[k])).material_index = mat_index


def finish(bm, name, materials):
    bmesh.ops.triangulate(bm, faces=bm.faces)
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
    mesh = bpy.data.meshes.new(name)
    bm.to_mesh(mesh)
    bm.free()
    for mat in materials:
        mesh.materials.append(mat)
    old = bpy.data.objects.get(name)
    if old is not None:
        bpy.data.objects.remove(old)
    obj = bpy.data.objects.new(name, mesh)
    bpy.context.scene.collection.objects.link(obj)
    return obj


# ----------------------------------------------------------------------------------------------- parts

def build_stand(rng):
    bm = bmesh.new()
    S_DARK, S_STONE, S_IRON, S_COAL, S_RUNE, S_FROST = range(6)
    # Stepped plinth.
    box(bm, (-PLINTH_HALF, -PLINTH_HALF, 0.0), (PLINTH_HALF, PLINTH_HALF, 0.12), S_DARK)
    box(bm, (-0.27, -0.27, 0.12), (0.27, 0.27, 0.22), S_STONE)
    # Octagonal column, tapering, with a capital flaring into the bowl's foot.
    lathe(bm, [(0.0, 0.22), (0.17, 0.22), (0.15, 0.62), (0.135, 1.04), (0.20, 1.10), (0.22, 1.15), (0.0, 1.15)],
          8, S_STONE)
    # Ice rune band around the column.
    lathe(bm, [(0.0, 0.56), (0.175, 0.56), (0.18, 0.60), (0.175, 0.70), (0.0, 0.70)], 8, S_RUNE)
    # Brazier bowl: revolved profile with a cavity, rim at BOWL_RIM_Z, coal bed at FLAME_BASE_Z.
    lathe(bm, [(0.0, 1.12), (0.20, 1.12), (0.33, 1.22), (0.41, 1.38), (0.45, BOWL_RIM_Z), (0.40, BOWL_RIM_Z),
               (0.34, 1.36), (0.24, FLAME_BASE_Z - 0.02), (0.0, FLAME_BASE_Z - 0.04)], 24, S_IRON)
    # Four claws rising from the rim, curling outward.
    for k in range(4):
        a = math.pi / 4 + k * math.pi / 2
        d = Vector((math.cos(a), math.sin(a), 0.0))
        bipyramid(bm, d * 0.42 + Vector((0, 0, BOWL_RIM_Z - 0.06)), d * 0.53 + Vector((0, 0, BOWL_RIM_Z + 0.20)),
                  0.035, 0.03, S_IRON, a)
    # Cold coals heaped on the bed.
    for i in range(7):
        a = rng.uniform(0, 2 * math.pi)
        r = rng.uniform(0.0, 0.2)
        c = Vector((math.cos(a) * r, math.sin(a) * r, FLAME_BASE_Z + rng.uniform(0.0, 0.03)))
        coal = bmesh.ops.create_icosphere(bm, subdivisions=1, radius=rng.uniform(0.06, 0.09))
        bmesh.ops.scale(bm, vec=(1.0, rng.uniform(0.7, 1.0), rng.uniform(0.5, 0.7)), verts=coal["verts"])
        bmesh.ops.translate(bm, vec=c, verts=coal["verts"])
        for f in {f for v in coal["verts"] for f in v.link_faces}:
            f.material_index = S_COAL
    # Frost crystals at the plinth's corners.
    for k in range(4):
        a = math.pi / 4 + k * math.pi / 2
        d = Vector((math.cos(a), math.sin(a), 0.0))
        for j in range(2):
            spread = Vector((-d.y, d.x, 0.0)) * rng.uniform(-0.12, 0.12)
            base = d * (PLINTH_HALF * 1.25) + spread + Vector((0, 0, 0.0))
            tip = base + d * rng.uniform(0.04, 0.12) + Vector((0, 0, rng.uniform(0.18, 0.32)))
            bipyramid(bm, base, tip, rng.uniform(0.03, 0.05), 0.03, S_FROST, rng.uniform(0, math.pi))
    return finish(bm, "TorchStand", (
        lit_material("TorchPlinth", STONE_DARK),
        lit_material("TorchStone", STONE),
        lit_material("TorchIron", IRON, roughness=0.5, metallic=0.6),
        lit_material("TorchCoal", COAL, roughness=1.0),
        lit_material("TorchRune", RUNE_ICE, roughness=0.3),
        lit_material("TorchFrost", FROST, roughness=0.2),
    ))


def build_flame(rng):
    bm = bmesh.new()
    S_CORE, S_CYAN, S_BLUE = range(3)
    # White-blue bulb sitting on the coals: visible between the tongues.
    lathe(bm, [(0.0, -0.04), (0.12, 0.02), (0.17, 0.12), (0.14, 0.26), (0.07, 0.38), (0.0, 0.46)], 12, S_CORE)
    # Central tongue, the tallest.
    tongue(bm, Vector((0, 0, 0.0)), FLAME_HEIGHT, 0.17, Vector((0.04, -0.03, 0.0)), 2.2, S_CYAN, flat=0.75)
    # Ring of tongues leaning out, alternating deep blue / cyan, heights falling off around the ring.
    count = 7
    for k in range(count):
        a = 2 * math.pi * k / count + rng.uniform(-0.15, 0.15)
        d = Vector((math.cos(a), math.sin(a), 0.0))
        height = rng.uniform(0.48, 0.78)
        lean = d * rng.uniform(0.08, 0.16) + Vector((-d.y, d.x, 0.0)) * rng.uniform(-0.05, 0.05)
        tongue(bm, d * 0.15 + Vector((0, 0, -0.02)), height, rng.uniform(0.11, 0.14), lean,
               rng.uniform(1.2, 2.6) * (1 if k % 2 else -1), S_BLUE if k % 2 == 0 else S_CYAN, flat=0.45)
    # Loose tongues licking above the fire.
    for k in range(3):
        a = 2 * math.pi * k / 3 + 0.6
        d = Vector((math.cos(a), math.sin(a), 0.0))
        base = d * 0.09 + Vector((0, 0, rng.uniform(0.78, 0.92)))
        tongue(bm, base, rng.uniform(0.16, 0.24), 0.04, d * 0.03, 1.5, S_CYAN if k else S_BLUE,
               flat=0.6, rings=6, sides=6)
    return finish(bm, "TorchFlame", (
        emission_material("FlameCore", FLAME_CORE),
        emission_material("FlameCyan", FLAME_CYAN),
        emission_material("FlameBlue", FLAME_BLUE),
    ))


# ----------------------------------------------------------------------------------------------- preview

def render_preview(path, stand, flame):
    """Two torches side by side: cold on the left, burning on the right."""
    scene = bpy.context.scene
    world = scene.world or bpy.data.worlds.new("World")
    scene.world = world
    world.use_nodes = True
    background = next(n for n in world.node_tree.nodes if n.type == "BACKGROUND")
    background.inputs["Color"].default_value = (0.05, 0.055, 0.065, 1.0)
    lit_copy = stand.copy()
    scene.collection.objects.link(lit_copy)
    stand.location = (0.9, 0.0, 0.0)
    lit_copy.location = (-0.9, 0.0, 0.0)
    flame.location = (-0.9, 0.0, FLAME_BASE_Z)
    sun_data = bpy.data.lights.new("PreviewSun", "SUN")
    sun_data.energy = 3.0
    sun = bpy.data.objects.new("PreviewSun", sun_data)
    sun.rotation_euler = (0.8, 0.2, 0.6)
    scene.collection.objects.link(sun)
    cam_data = bpy.data.cameras.new("PreviewCam")
    cam = bpy.data.objects.new("PreviewCam", cam_data)
    scene.collection.objects.link(cam)
    cam.location = (0.0, -4.6, 2.2)
    cam.rotation_euler = (Vector((0.0, 0.0, 1.1)) - cam.location).to_track_quat("-Z", "Y").to_euler()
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
    scene.render.resolution_x = 640
    scene.render.resolution_y = 480
    scene.render.filepath = path
    bpy.ops.render.render(write_still=True)
    # Back to the authored layout: the cook reads the objects as they are saved.
    for obj, data, remove in ((cam, cam_data, bpy.data.cameras.remove), (sun, sun_data, bpy.data.lights.remove)):
        bpy.data.objects.remove(obj)
        remove(data)
    bpy.data.objects.remove(lit_copy)
    stand.location = (0.0, 0.0, 0.0)
    flame.location = (0.0, 0.0, 0.0)


def main(argv):
    args = argv[argv.index("--") + 1:] if "--" in argv else []
    out = args[args.index("--out") + 1] if "--out" in args else None
    preview = args[args.index("--preview") + 1] if "--preview" in args else None

    if out is not None:  # headless: start from an empty scene
        for obj in list(bpy.data.objects):
            bpy.data.objects.remove(obj)
    rng = random.Random(SEED)
    stand = build_stand(rng)
    flame = build_flame(rng)
    for obj in (stand, flame):
        print(f"built {obj.name}: {len(obj.data.vertices)} verts, {len(obj.data.polygons)} faces, "
              f"dims {tuple(round(d, 3) for d in obj.dimensions)}")
    if preview is not None:
        render_preview(preview, stand, flame)
    if out is not None:
        bpy.ops.wm.save_as_mainfile(filepath=out)
        print(f"saved {out}")


main(sys.argv)
