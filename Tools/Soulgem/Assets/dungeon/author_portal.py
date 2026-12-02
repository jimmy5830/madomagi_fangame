"""Procedurally builds the dimension gate (차원문) and saves Portal.blend.

The gate used to be part of the exit stair (the arched doorway on Upstair's landing). It is now its own asset so the
same door can stand anywhere: on top of the dungeon's exit stair, where Madoka walks into it (Client
MapTransitionCutscene), and at the Test map's player spawn, where she walks out of it as the picture fades in
(game::PortalSpot, MapDefinition::portals). Two objects, cooked on their own (Client/CMakeLists.txt):

    PortalFrame : two stone pillars, a dark lintel across them and a frost crystal keystone. Lit (Principled).
    PortalVeil  : the lime veil filling the opening: a dark-lime slab with a bright lime panel on BOTH faces (the
                  gate is walked through either way). Emissive; the engine dims it while the dungeon stair is sealed,
                  pulses it once open, and flares it as Madoka steps through.

Run headless (no open scene is touched):
    blender -b --factory-startup --python Tools/Soulgem/Assets/dungeon/author_portal.py -- \
        --out Tools/Soulgem/Assets/dungeon/source/Portal.blend [--preview <png>]

Conventions (Blender space, metres, cooked with --pivot object --forward=-Y --scale 1), as author_upstair.py: origin =
the middle of the threshold, on the floor, halfway through the gate's depth. The opening faces Blender +/-Y (engine
-/+Z after the cook): walking through it is moving along engine +Z (or -Z) in the gate's own space. Every piece is a
closed solid, so the cooked winding check (--strict) passes. Colors are sRGB hex / 255.
The numbers marked "= PortalTuning" are repeated in Common/include/Common/Game/Portal.h (collision, walk-through).
"""

import math
import sys

import bmesh
import bpy
from mathutils import Vector

OPENING_HALF = 1.1    # = PortalTuning::kOpeningHalf: clear half width between the pillars
PILLAR_OUTER = 1.5    # = PortalTuning::kPillarOuter: outer face of each pillar
DEPTH_HALF = 0.225    # = PortalTuning::kDepthHalf: the gate is 0.45 m deep
OPENING_HEIGHT = 1.9  # = PortalTuning::kOpeningHeight: underside of the lintel
LINTEL_HALF = 1.8     # lintel overhangs the pillars (on the stair it spans the side walls)
LINTEL_TOP = 2.25     # = PortalTuning::kLintelTop
VEIL_HALF = 0.075     # dark veil slab half thickness
PANEL_INSET = 0.2     # bright panel inset from the opening's edges

STONE = (0x6E / 255, 0x6C / 255, 0x72 / 255, 1.0)       # #6E6C72, the stair's (and torch's) stone
STONE_DARK = (0x4A / 255, 0x49 / 255, 0x50 / 255, 1.0)  # #4A4950 lintel
FROST = (0xC8 / 255, 0xEC / 255, 0xFA / 255, 1.0)       # #C8ECFA keystone crystal
LIME_DARK = (0x3E / 255, 0x7C / 255, 0x14 / 255, 1.0)   # #3E7C14 veil slab
LIME = (0xA8 / 255, 0xFF / 255, 0x3E / 255, 1.0)        # #A8FF3E veil panels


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

def build_frame():
    bm = bmesh.new()
    S_STONE, S_DARK, S_FROST = range(3)
    for sign in (-1, 1):
        x0, x1 = sorted((sign * OPENING_HALF, sign * PILLAR_OUTER))
        box(bm, (x0, -DEPTH_HALF, 0.0), (x1, DEPTH_HALF, OPENING_HEIGHT), S_STONE)
    box(bm, (-LINTEL_HALF, -DEPTH_HALF, OPENING_HEIGHT), (LINTEL_HALF, DEPTH_HALF, LINTEL_TOP), S_DARK)
    bipyramid(bm, Vector((0.0, 0.0, LINTEL_TOP - 0.1)), Vector((0.0, 0.0, LINTEL_TOP + 0.5)), 0.2, 0.12, S_FROST,
              0.0, waist=0.35)
    return finish(bm, "PortalFrame", (
        lit_material("StairStone", STONE),
        lit_material("StairWall", STONE_DARK),
        lit_material("StairFrost", FROST, roughness=0.2),
    ))


def build_veil():
    bm = bmesh.new()
    S_DARK, S_LIME = range(2)
    box(bm, (-OPENING_HALF, -VEIL_HALF, 0.04), (OPENING_HALF, VEIL_HALF, OPENING_HEIGHT), S_DARK)
    px = OPENING_HALF - PANEL_INSET
    for sign in (-1, 1):  # a bright panel on each face
        y0, y1 = sorted((sign * VEIL_HALF, sign * (VEIL_HALF + 0.03)))
        box(bm, (-px, y0, PANEL_INSET), (px, y1, OPENING_HEIGHT - PANEL_INSET), S_LIME)
    return finish(bm, "PortalVeil", (
        emission_material("ExitPad", LIME_DARK),
        emission_material("ExitRune", LIME),
    ))


# ----------------------------------------------------------------------------------------------- preview

def render_preview(path):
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
    cam.location = (3.2, 5.2, 2.4)
    cam.rotation_euler = (Vector((0.0, 0.0, 1.25)) - cam.location).to_track_quat("-Z", "Y").to_euler()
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
    for obj in (build_frame(), build_veil()):
        print(f"built {obj.name}: {len(obj.data.vertices)} verts, {len(obj.data.polygons)} faces, "
              f"dims {tuple(round(d, 3) for d in obj.dimensions)}")
    if preview is not None:
        render_preview(preview)
    if out is not None:
        bpy.ops.wm.save_as_mainfile(filepath=out)
        print(f"saved {out}")


main(sys.argv)
