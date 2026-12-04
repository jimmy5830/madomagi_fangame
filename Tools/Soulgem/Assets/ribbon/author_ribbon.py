"""Procedurally builds Mami's yellow ribbon and saves Ribbon.blend.

Mami throws the ribbon at a ribbon stick (Common/include/Common/Game/Ribbon.h); it wraps the stick and pulls her to
it. Two objects, cooked on their own (Client/CMakeLists.txt) so the client can place and animate each (RibbonGrapple):

    RibbonBand : a straight, twisting strip of unit length from the origin along Blender -Y (engine +Z). The engine
                 stretches it along its length from her hand to the ribbon's tip (cast) or to the wrap (pull), so the
                 band keeps its width and thickness at any length.
    RibbonCoil : the band wound round the stick: a helix of COIL_TURNS turns about Blender +Z (engine +Y), centred
                 on the origin, which the engine puts on the stick's axis at the wrap point. The engine winds it on by
                 growing its height from 0 while spinning it (RibbonGrapple wrap phase).

Run headless (no open scene is touched):
    blender -b --factory-startup --python Tools/Soulgem/Assets/ribbon/author_ribbon.py -- \
        --out Tools/Soulgem/Assets/ribbon/source/Ribbon.blend [--preview <png>]

Conventions (Blender space, metres, cooked with --pivot object --forward=-Y --scale 1). Both are closed solids (swept
rectangles with end caps), so the cooked winding check (--strict) passes. Lit (Principled), one material.
"""

import math
import sys

import bmesh
import bpy
from mathutils import Vector

YELLOW = (0xFF / 255, 0xC8 / 255, 0x2E / 255, 1.0)  # #FFC82E, Mami's ribbon gold
WIDTH = 0.09          # band width, m
THICKNESS = 0.008     # band thickness, m
BAND_SEGMENTS = 48    # along the unit length
BAND_TWISTS = 2.0     # full turns of the band about its own length over the unit length

STICK_RADIUS = 0.05   # = RibbonTuning::kStickRadius (author_stick.py RADIUS)
COIL_GAP = 0.004      # between the stick and the coil's inner face
COIL_TURNS = 3.5
COIL_HEIGHT = 0.42    # m from the lowest to the highest turn's centre line
COIL_WIDTH = 0.06     # band width on the coil (vertical), m
COIL_SEGMENTS_PER_TURN = 28


def lit_material(name, color, roughness):
    mat = bpy.data.materials.get(name) or bpy.data.materials.new(name)
    mat.use_nodes = True
    bsdf = next(n for n in mat.node_tree.nodes if n.type == "BSDF_PRINCIPLED")
    inputs = {s.identifier: s for s in bsdf.inputs}
    inputs["Base Color"].default_value = color
    inputs["Roughness"].default_value = roughness
    mat.diffuse_color = color
    return mat


def sweep(bm, sections):
    """Closed solid through `sections`: lists of 4 corner points, consecutive sections joined by quads, ends capped."""
    rings = [[bm.verts.new(p) for p in section] for section in sections]
    for a, b in zip(rings, rings[1:]):
        for k in range(4):
            bm.faces.new((a[k], a[(k + 1) % 4], b[(k + 1) % 4], b[k]))
    bm.faces.new(rings[0][::-1])
    bm.faces.new(rings[-1])


def finish(bm, name, material):
    bmesh.ops.triangulate(bm, faces=bm.faces)
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
    mesh = bpy.data.meshes.new(name)
    bm.to_mesh(mesh)
    bm.free()
    mesh.materials.append(material)
    old = bpy.data.objects.get(name)
    if old is not None:
        bpy.data.objects.remove(old)
    obj = bpy.data.objects.new(name, mesh)
    bpy.context.scene.collection.objects.link(obj)
    return obj


def build_band(material):
    bm = bmesh.new()
    sections = []
    for i in range(BAND_SEGMENTS + 1):
        t = i / BAND_SEGMENTS
        angle = 2.0 * math.pi * BAND_TWISTS * t
        across = Vector((math.cos(angle), 0.0, math.sin(angle)))   # width direction, turning about Y
        normal = Vector((-math.sin(angle), 0.0, math.cos(angle)))  # thickness direction
        centre = Vector((0.0, -t, 0.0))
        w, h = across * (WIDTH * 0.5), normal * (THICKNESS * 0.5)
        sections.append([centre - w - h, centre + w - h, centre + w + h, centre - w + h])
    sweep(bm, sections)
    return finish(bm, "RibbonBand", material)


def build_coil(material):
    bm = bmesh.new()
    segments = round(COIL_TURNS * COIL_SEGMENTS_PER_TURN)
    r_in = STICK_RADIUS + COIL_GAP
    r_out = r_in + THICKNESS
    sections = []
    for i in range(segments + 1):
        t = i / segments
        angle = 2.0 * math.pi * COIL_TURNS * t
        radial = Vector((math.cos(angle), math.sin(angle), 0.0))
        z = (t - 0.5) * COIL_HEIGHT
        lo, hi = Vector((0.0, 0.0, z - COIL_WIDTH * 0.5)), Vector((0.0, 0.0, z + COIL_WIDTH * 0.5))
        sections.append([radial * r_in + lo, radial * r_out + lo, radial * r_out + hi, radial * r_in + hi])
    sweep(bm, sections)
    return finish(bm, "RibbonCoil", material)


def render_preview(path, objects):
    scene = bpy.context.scene
    world = scene.world or bpy.data.worlds.new("World")
    scene.world = world
    world.use_nodes = True
    background = next(n for n in world.node_tree.nodes if n.type == "BACKGROUND")
    background.inputs["Color"].default_value = (0.3, 0.3, 0.32, 1.0)
    band, coil = objects
    band.scale = (1.0, 0.6, 1.0)          # a 0.6 m piece of band beside the coil
    band.location = (0.25, 0.3, 0.0)
    cam = bpy.data.objects.new("PreviewCam", bpy.data.cameras.new("PreviewCam"))
    scene.collection.objects.link(cam)
    cam.location = (0.9, -1.1, 0.5)
    cam.rotation_euler = (Vector((0.1, 0.0, 0.0)) - cam.location).to_track_quat("-Z", "Y").to_euler()
    scene.camera = cam
    scene.render.engine = "BLENDER_WORKBENCH"
    scene.display.shading.light = "STUDIO"
    scene.render.resolution_x = 480
    scene.render.resolution_y = 480
    scene.render.filepath = path
    bpy.ops.render.render(write_still=True)
    bpy.data.objects.remove(cam)
    band.scale = (1.0, 1.0, 1.0)
    band.location = (0.0, 0.0, 0.0)


def main(argv):
    args = argv[argv.index("--") + 1:] if "--" in argv else []
    out = args[args.index("--out") + 1] if "--out" in args else None
    preview = args[args.index("--preview") + 1] if "--preview" in args else None
    if out is not None:  # headless: start from an empty scene
        for obj in list(bpy.data.objects):
            bpy.data.objects.remove(obj)
    material = lit_material("RibbonYellow", YELLOW, roughness=0.5)
    objects = (build_band(material), build_coil(material))
    for obj in objects:
        print(f"built {obj.name}: {len(obj.data.vertices)} verts, {len(obj.data.polygons)} faces, "
              f"dims {tuple(round(d, 3) for d in obj.dimensions)}")
    if preview is not None:
        render_preview(preview, objects)
    if out is not None:
        bpy.ops.wm.save_as_mainfile(filepath=out)
        print(f"saved {out}")


main(sys.argv)
