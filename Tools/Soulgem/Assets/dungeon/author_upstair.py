"""Procedurally builds the dungeon exit stair (up to the next floor) and saves Upstair.blend.

The stair stands in the start room. It is sealed while the torch puzzle (Common/Game/TorchPuzzle.h) is unsolved; once
every torch burns, the seal shatters, the lime pad in front of the stair lights up, and stepping on the pad leaves for
the next map (Client/src/Gameplay/DungeonProps.h). Three objects, cooked on their own (Client/CMakeLists.txt):

    Upstair     : stone flight of steps with lighter tread slabs, side walls following the slope and newel posts
                  crowned with frost crystals. Lit (Principled).
    UpstairGlow : the lime part that answers the puzzle: the exit pad on the floor in front of the first step (a
                  dark-lime slab inlaid with bright chevrons pointing up the stair). Emissive; the engine dims it while
                  sealed and pulses it once open.
    UpstairSeal : the frost lattice barring the foot of the stair while the puzzle is unsolved: ice bars, two cross
                  bands and a deep-blue lock crystal in the middle. Emissive; drawn only while sealed.

Run headless (no open scene is touched):
    blender -b --factory-startup --python Tools/Soulgem/Assets/dungeon/author_upstair.py -- \
        --out Tools/Soulgem/Assets/dungeon/source/Upstair.blend [--preview <png>]

Conventions (Blender space, metres, cooked with --pivot object --forward=-Y --scale 1): origin = the middle of the
first step's front edge, on the floor. The stair climbs toward Blender -Y (engine +Z after the cook), so in engine
space it covers x in [-OUTER_HALF, OUTER_HALF], z in [0, DEPTH], and the pad lies in front of it at negative z.
Every piece is a closed solid, so the cooked winding check (--strict) passes. Colors are sRGB hex / 255.
The numbers marked "= author_test2" are repeated in Maps/DungeonTest2/author_test2.py (collision and exit pad).

The gate on the top landing is not part of this file: it is the dimension gate of author_portal.py (Portal.blend),
which the engine stands on the landing against its back edge (DungeonProps, game::StairPortalOffset), so the very
same door also stands at the Test map's spawn.
"""

import math
import sys

import bmesh
import bpy
from mathutils import Vector

STEPS = 8
RISE = 0.3
RUN = 0.4
DEPTH = 4.1           # = author_test2 STAIR_DEPTH: front of the first step to the back of the landing
HALF_WIDTH = 1.5      # walkable half width between the side walls
WALL_THICKNESS = 0.3
OUTER_HALF = HALF_WIDTH + WALL_THICKNESS + 0.05  # = author_test2 STAIR_HALF_WIDTH (newel posts stick out 5 cm)
TOP = STEPS * RISE    # landing height
RAIL = 0.9            # side wall height above the steps
PAD_NEAR = 0.1        # = author_test2 PAD_NEAR: the pad starts this far in front of the first step ...
PAD_FAR = 1.3         # = author_test2 PAD_FAR: ... and ends here
PAD_HALF = 1.5        # = author_test2 PAD_HALF_WIDTH

STONE = (0x6E / 255, 0x6C / 255, 0x72 / 255, 1.0)       # #6E6C72, the torch's stone
STONE_DARK = (0x4A / 255, 0x49 / 255, 0x50 / 255, 1.0)  # #4A4950 side walls
TREAD = (0x8C / 255, 0x8A / 255, 0x90 / 255, 1.0)       # #8C8A90 worn tread slabs
FROST = (0xC8 / 255, 0xEC / 255, 0xFA / 255, 1.0)       # #C8ECFA crystals on the posts

LIME_DARK = (0x3E / 255, 0x7C / 255, 0x14 / 255, 1.0)   # #3E7C14 pad slab and doorway veil
LIME = (0xA8 / 255, 0xFF / 255, 0x3E / 255, 1.0)        # #A8FF3E chevrons, the "rectangle" of the dungeon sketch

ICE = (0x9F / 255, 0xE4 / 255, 0xFF / 255, 1.0)         # #9FE4FF seal bars
ICE_BAND = (0x4F / 255, 0xA8 / 255, 0xFF / 255, 1.0)    # #4FA8FF cross bands
ICE_LOCK = (0x2F / 255, 0x6E / 255, 0xFF / 255, 1.0)    # #2F6EFF lock crystal, the torch flame's deep blue


# ----------------------------------------------------------------------------------------------- materials

def lit_material(name, color, roughness=0.85):
    mat = bpy.data.materials.get(name) or bpy.data.materials.new(name)
    mat.use_nodes = True
    bsdf = next(n for n in mat.node_tree.nodes if n.type == "BSDF_PRINCIPLED")
    inputs = {s.identifier: s for s in bsdf.inputs}
    inputs["Base Color"].default_value = color
    inputs["Roughness"].default_value = roughness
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

def box(bm, lo, hi, mat_index):
    cube = bmesh.ops.create_cube(bm, size=1.0)
    for v in cube["verts"]:
        v.co = Vector((lo[0] if v.co.x < 0 else hi[0], lo[1] if v.co.y < 0 else hi[1], lo[2] if v.co.z < 0 else hi[2]))
    for f in {f for v in cube["verts"] for f in v.link_faces}:
        f.material_index = mat_index


def extrude_profile(bm, profile, x0, x1, mat_index):
    """A side profile [(y, z), ...] (a simple polygon, may be concave) extruded across x in [x0, x1]."""
    left = [bm.verts.new((x0, y, z)) for y, z in profile]
    right = [bm.verts.new((x1, y, z)) for y, z in profile]
    n = len(profile)
    for i in range(n):
        j = (i + 1) % n
        bm.faces.new((left[i], left[j], right[j], right[i])).material_index = mat_index
    bm.faces.new(list(reversed(left))).material_index = mat_index
    bm.faces.new(right).material_index = mat_index


def bipyramid(bm, base, tip, width, depth, mat_index, twist=0.0, waist=0.28):
    """A four-sided crystal from `base` to `tip`, widest `waist` of the way."""
    axis = (tip - base).normalized()
    helper = Vector((0, 0, 1)) if abs(axis.z) < 0.9 else Vector((1, 0, 0))
    u = axis.cross(helper).normalized()
    v = axis.cross(u).normalized()
    c, s = math.cos(twist), math.sin(twist)
    u, v = u * c + v * s, v * c - u * s
    mid = base + (tip - base) * waist
    b = bm.verts.new(base)
    t = bm.verts.new(tip)
    ring = [bm.verts.new(mid + u * width), bm.verts.new(mid + v * depth),
            bm.verts.new(mid - u * width), bm.verts.new(mid - v * depth)]
    for k in range(4):
        r0, r1 = ring[k], ring[(k + 1) % 4]
        bm.faces.new((b, r1, r0)).material_index = mat_index
        bm.faces.new((r0, r1, t)).material_index = mat_index


def prism(bm, points, z0, z1, mat_index):
    """A convex or concave polygon [(x, y), ...] (counter-clockwise from above) extruded from z0 to z1."""
    bottom = [bm.verts.new((x, y, z0)) for x, y in points]
    top = [bm.verts.new((x, y, z1)) for x, y in points]
    n = len(points)
    for i in range(n):
        j = (i + 1) % n
        bm.faces.new((bottom[i], bottom[j], top[j], top[i])).material_index = mat_index
    bm.faces.new(list(reversed(bottom))).material_index = mat_index
    bm.faces.new(top).material_index = mat_index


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

def build_stair():
    bm = bmesh.new()
    S_STONE, S_DARK, S_TREAD, S_FROST = range(4)
    # Flight + landing as one saw-tooth profile (climbing toward -Y), extruded across the walkable width.
    profile = [(0.0, 0.0), (0.0, RISE)]
    for i in range(1, STEPS):
        profile += [(-i * RUN, i * RISE), (-i * RUN, (i + 1) * RISE)]
    profile += [(-DEPTH, TOP), (-DEPTH, 0.0)]
    extrude_profile(bm, profile, -HALF_WIDTH, HALF_WIDTH, S_STONE)
    # Tread slabs with a 4 cm nosing; the last one is the landing.
    for i in range(STEPS):
        far = -DEPTH if i == STEPS - 1 else -(i + 1) * RUN
        box(bm, (-HALF_WIDTH + 0.04, far, (i + 1) * RISE), (HALF_WIDTH - 0.04, -i * RUN + 0.04, (i + 1) * RISE + 0.04),
            S_TREAD)
    # Side walls following the slope.
    wall = [(0.0, 0.0), (0.0, RISE + RAIL), (-(STEPS - 1) * RUN, TOP + RAIL), (-DEPTH, TOP + RAIL), (-DEPTH, 0.0)]
    for sign in (-1, 1):
        x_in, x_out = sign * HALF_WIDTH, sign * (HALF_WIDTH + WALL_THICKNESS)
        extrude_profile(bm, wall, min(x_in, x_out), max(x_in, x_out), S_DARK)
        # Newel post at the foot, crowned with a frost crystal.
        x0, x1 = sorted((sign * (HALF_WIDTH - 0.02), sign * OUTER_HALF))
        box(bm, (x0, -0.45, 0.0), (x1, 0.05, 1.45), S_STONE)
        cx = (x0 + x1) * 0.5
        bipyramid(bm, Vector((cx, -0.2, 1.45)), Vector((cx, -0.2, 1.95)), 0.13, 0.13, S_FROST, math.pi / 4)
    return finish(bm, "Upstair", (
        lit_material("StairStone", STONE),
        lit_material("StairWall", STONE_DARK),
        lit_material("StairTread", TREAD),
        lit_material("StairFrost", FROST, roughness=0.2),
    ))


def build_glow():
    bm = bmesh.new()
    S_DARK, S_LIME = range(2)
    # Exit pad in front of the first step (Blender +Y = in front).
    box(bm, (-PAD_HALF, PAD_NEAR, 0.0), (PAD_HALF, PAD_FAR, 0.03), S_DARK)
    # Three chevrons pointing up the stair (toward -Y), inlaid on the pad.
    for k in range(3):
        y = PAD_FAR - 0.38 - k * 0.3
        w, t, half = 0.55, 0.2, 0.07  # arm reach, arm rise along y, half thickness
        prism(bm, [(-w, y + t), (-w, y + t - 2 * half), (0.0, y - 2 * half), (w, y + t - 2 * half), (w, y + t),
                   (0.0, y)][::-1], 0.03, 0.045, S_LIME)
    # Border strip around the pad.
    for lo, hi in (((-PAD_HALF, PAD_NEAR, 0.03), (PAD_HALF, PAD_NEAR + 0.06, 0.045)),
                   ((-PAD_HALF, PAD_FAR - 0.06, 0.03), (PAD_HALF, PAD_FAR, 0.045)),
                   ((-PAD_HALF, PAD_NEAR + 0.06, 0.03), (-PAD_HALF + 0.06, PAD_FAR - 0.06, 0.045)),
                   ((PAD_HALF - 0.06, PAD_NEAR + 0.06, 0.03), (PAD_HALF, PAD_FAR - 0.06, 0.045))):
        box(bm, lo, hi, S_LIME)
    return finish(bm, "UpstairGlow", (
        emission_material("ExitPad", LIME_DARK),
        emission_material("ExitRune", LIME),
    ))


def build_seal():
    bm = bmesh.new()
    S_BAR, S_BAND, S_LOCK = range(3)
    y = 0.12  # just in front of the first riser, inside the newel posts
    bars = 10
    for k in range(bars):
        x = -1.35 + 2.7 * k / (bars - 1)
        height = 1.75 + 0.45 * math.cos(math.pi * (k - (bars - 1) / 2) / bars)  # taller in the middle
        bipyramid(bm, Vector((x, y, -0.02)), Vector((x, y, height)), 0.07, 0.06, S_BAR, 0.4 * k, waist=0.6)
    for z in (0.65, 1.35):
        box(bm, (-1.45, y - 0.05, z - 0.05), (1.45, y + 0.05, z + 0.05), S_BAND)
    # Lock crystal: an octahedron straddling the upper band.
    centre = Vector((0.0, y, 1.05))
    bipyramid(bm, centre - Vector((0, 0, 0.32)), centre + Vector((0, 0, 0.32)), 0.24, 0.12, S_LOCK, 0.0, waist=0.5)
    return finish(bm, "UpstairSeal", (
        emission_material("SealIce", ICE),
        emission_material("SealBand", ICE_BAND),
        emission_material("SealLock", ICE_LOCK),
    ))


# ----------------------------------------------------------------------------------------------- preview

def render_preview(path, objects):
    scene = bpy.context.scene
    world = scene.world or bpy.data.worlds.new("World")
    scene.world = world
    world.use_nodes = True
    background = next(n for n in world.node_tree.nodes if n.type == "BACKGROUND")
    background.inputs["Color"].default_value = (0.05, 0.055, 0.065, 1.0)
    sun_data = bpy.data.lights.new("PreviewSun", "SUN")
    sun_data.energy = 3.0
    sun = bpy.data.objects.new("PreviewSun", sun_data)
    sun.rotation_euler = (0.8, 0.2, 2.4)
    scene.collection.objects.link(sun)
    cam_data = bpy.data.cameras.new("PreviewCam")
    cam = bpy.data.objects.new("PreviewCam", cam_data)
    scene.collection.objects.link(cam)
    cam.location = (5.5, 6.5, 4.6)
    cam.rotation_euler = (Vector((0.0, -1.6, 1.3)) - cam.location).to_track_quat("-Z", "Y").to_euler()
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
    for obj, data, remove in ((cam, cam_data, bpy.data.cameras.remove), (sun, sun_data, bpy.data.lights.remove)):
        bpy.data.objects.remove(obj)
        remove(data)


def main(argv):
    args = argv[argv.index("--") + 1:] if "--" in argv else []
    out = args[args.index("--out") + 1] if "--out" in args else None
    preview = args[args.index("--preview") + 1] if "--preview" in args else None

    if out is not None:  # headless: start from an empty scene
        for obj in list(bpy.data.objects):
            bpy.data.objects.remove(obj)
    objects = (build_stair(), build_glow(), build_seal())
    for obj in objects:
        print(f"built {obj.name}: {len(obj.data.vertices)} verts, {len(obj.data.polygons)} faces, "
              f"dims {tuple(round(d, 3) for d in obj.dimensions)}")
    if preview is not None:
        render_preview(preview, objects)
    if out is not None:
        bpy.ops.wm.save_as_mainfile(filepath=out)
        print(f"saved {out}")


main(sys.argv)
