"""Procedurally builds the ribbon stick and saves Stick.blend.

A ribbon stick is a thin black pole Mami throws her ribbon at: the ribbon wraps it and pulls her to it
(Common/include/Common/Game/Ribbon.h, game::StickSpot in the map tables). One object, cooked on its own
(Client/CMakeLists.txt):

    Stick : a black cylinder, RADIUS thick and HEIGHT tall, standing on the origin. Lit (Principled).

Run headless (no open scene is touched):
    blender -b --factory-startup --python Tools/Soulgem/Assets/stick/author_stick.py -- \
        --out Tools/Soulgem/Assets/stick/source/Stick.blend [--preview <png>]

Conventions (Blender space, metres, cooked with --pivot object --forward=-Y --scale 1): origin = the foot of the pole
on the floor, the pole along +Z (engine +Y). Closed solid, so the cooked winding check (--strict) passes.
RADIUS and HEIGHT are repeated in game::RibbonTuning (kStickRadius, kStickHeight): change both together.
"""

import sys

import bmesh
import bpy

RADIUS = 0.05     # = RibbonTuning::kStickRadius
HEIGHT = 4.0      # = RibbonTuning::kStickHeight
SEGMENTS = 16
BLACK = (0x14 / 255, 0x14 / 255, 0x16 / 255, 1.0)  # #141416


def lit_material(name, color, roughness):
    mat = bpy.data.materials.get(name) or bpy.data.materials.new(name)
    mat.use_nodes = True
    bsdf = next(n for n in mat.node_tree.nodes if n.type == "BSDF_PRINCIPLED")
    inputs = {s.identifier: s for s in bsdf.inputs}
    inputs["Base Color"].default_value = color
    inputs["Roughness"].default_value = roughness
    mat.diffuse_color = color
    return mat


def build_stick():
    bm = bmesh.new()
    bmesh.ops.create_cone(bm, cap_ends=True, cap_tris=False, segments=SEGMENTS, radius1=RADIUS, radius2=RADIUS,
                          depth=HEIGHT)
    bmesh.ops.translate(bm, verts=bm.verts, vec=(0.0, 0.0, HEIGHT * 0.5))  # foot on the origin
    bmesh.ops.triangulate(bm, faces=bm.faces)
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
    mesh = bpy.data.meshes.new("Stick")
    bm.to_mesh(mesh)
    bm.free()
    mesh.materials.append(lit_material("StickBlack", BLACK, roughness=0.45))
    old = bpy.data.objects.get("Stick")
    if old is not None:
        bpy.data.objects.remove(old)
    obj = bpy.data.objects.new("Stick", mesh)
    bpy.context.scene.collection.objects.link(obj)
    return obj


def render_preview(path):
    from mathutils import Vector
    scene = bpy.context.scene
    world = scene.world or bpy.data.worlds.new("World")
    scene.world = world
    world.use_nodes = True
    background = next(n for n in world.node_tree.nodes if n.type == "BACKGROUND")
    background.inputs["Color"].default_value = (0.6, 0.6, 0.6, 1.0)
    cam = bpy.data.objects.new("PreviewCam", bpy.data.cameras.new("PreviewCam"))
    scene.collection.objects.link(cam)
    cam.location = (3.0, -5.0, 2.5)
    cam.rotation_euler = (Vector((0.0, 0.0, 2.0)) - cam.location).to_track_quat("-Z", "Y").to_euler()
    scene.camera = cam
    scene.render.engine = "BLENDER_WORKBENCH"
    scene.render.resolution_x = 320
    scene.render.resolution_y = 480
    scene.render.filepath = path
    bpy.ops.render.render(write_still=True)
    bpy.data.objects.remove(cam)


def main(argv):
    args = argv[argv.index("--") + 1:] if "--" in argv else []
    out = args[args.index("--out") + 1] if "--out" in args else None
    preview = args[args.index("--preview") + 1] if "--preview" in args else None
    if out is not None:  # headless: start from an empty scene
        for obj in list(bpy.data.objects):
            bpy.data.objects.remove(obj)
    obj = build_stick()
    print(f"built {obj.name}: {len(obj.data.vertices)} verts, {len(obj.data.polygons)} faces, "
          f"dims {tuple(round(d, 3) for d in obj.dimensions)}")
    if preview is not None:
        render_preview(preview)
    if out is not None:
        bpy.ops.wm.save_as_mainfile(filepath=out)
        print(f"saved {out}")


main(sys.argv)
