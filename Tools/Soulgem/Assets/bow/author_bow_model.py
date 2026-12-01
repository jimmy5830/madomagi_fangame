"""Procedurally builds the Frost Archer's bow and arrow (docs/archer.md sections 5 and 6) into the open scene.

Bow.blend is kept apart from Madoka.blend: the props are cooked on their own (Client/CMakeLists.txt) and attached
in the engine to Madoka's socket bones (Socket.Bow in the left hand, Socket.Nock in the right).

Run inside Blender with Bow.blend open (Scripting tab, or the MCP), then save the .blend:
    exec(open(r"<repo>/Tools/Soulgem/Assets/bow/author_bow_model.py").read())
author_bow.py (Madoka's bow clips) loads this file with BOW_MODEL_LIBRARY = True to preview the props on her.

Conventions (Blender space, meters, cooked with --pivot object --forward=-Y --scale 1):
    the arrow flies toward -Y (engine +Z), up = +Z (engine +Y).
    Bow : origin = the grip; limbs along +/-Z; the string side is +Y (toward the archer).
    Arrow: origin = the shaft centre (archer.md section 6); the head points to -Y.
The engine keeps a copy of the numbers it needs (string tips, nock point, arrow length) in
Client/src/Gameplay/BowRig.h. Change both together.

Material colors: the client renders to a UNORM back buffer and uses the cooked base color as-is, so the base
colors below are the sRGB hex values divided by 255 (the colors appear on screen exactly as the hex values).
"""

import math

import bmesh
import bpy
from mathutils import Vector

# ----- Bow (meters) -------------------------------------------------------------------------------------------
LIMB_TIP_Z = 0.65        # tip height above/below the grip -> 1.3 m bow
BRACE = 0.17             # string distance behind the grip (the tips sit at y = +BRACE)
RISER_HALF = 0.11        # straight grip section, +/- along Z
RISER_RADIUS = 0.02
LIMB_WIDTH = (0.034, 0.012)      # side to side (X), root -> tip
LIMB_THICKNESS = (0.016, 0.008)  # front to back (Y), root -> tip
LIMB_SEGMENTS = 14
RING = 8                 # vertices around each cross-section

# ----- Arrow (meters, archer.md section 6) ------------------------------------------------------------------
ARROW_LENGTH = 0.70      # head tip to the nock end
SHAFT_RADIUS = 0.012
HEAD_LENGTH = 0.12
HEAD_WIDTH = 0.06

ICE_BLUE = (0x9C / 255, 0xD8 / 255, 0xFF / 255, 1.0)
GRIP = (0x2A / 255, 0x3A / 255, 0x55 / 255, 1.0)
ARROW_HEAD = (0x2F / 255, 0x7B / 255, 0xFF / 255, 1.0)   # #2F7BFF
ARROW_SHAFT = (0xF2 / 255, 0xF2 / 255, 0xF2 / 255, 1.0)  # #F2F2F2


def material(name, color):
    mat = bpy.data.materials.get(name) or bpy.data.materials.new(name)
    mat.use_nodes = True
    bsdf = next(n for n in mat.node_tree.nodes if n.type == "BSDF_PRINCIPLED")
    bsdf.inputs["Base Color"].default_value = color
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


def ring(bm, center, half_x, half_y, axis_y=Vector((0, 1, 0))):
    """Elliptic cross-section in the plane spanned by X and `axis_y` around `center`."""
    verts = []
    for k in range(RING):
        a = 2.0 * math.pi * k / RING
        verts.append(bm.verts.new(center + Vector((half_x * math.cos(a), 0, 0)) + axis_y * (half_y * math.sin(a))))
    return verts


def bridge(bm, a, b, mat_index):
    for k in range(RING):
        k1 = (k + 1) % RING
        face = bm.faces.new((a[k], a[k1], b[k1], b[k]))
        face.material_index = mat_index


def cap(bm, loop, mat_index, reverse=False):
    face = bm.faces.new(list(reversed(loop)) if reverse else loop)
    face.material_index = mat_index


def limb_point(u, sign):
    """Limb centre line from the riser end (u = 0) to the tip (u = 1): curves back to the string side."""
    z = RISER_HALF + (LIMB_TIP_Z - RISER_HALF) * u
    y = BRACE * (u ** 1.8)
    return Vector((0.0, y, sign * z))


def build_bow():
    bm = bmesh.new()
    # Riser (grip): a straight cylinder along Z.
    bottom = ring(bm, Vector((0, 0, -RISER_HALF)), RISER_RADIUS, RISER_RADIUS * 1.2, Vector((0, 1, 0)))
    for sign in (1.0, -1.0):
        prev = None
        for i in range(LIMB_SEGMENTS + 1):
            u = i / LIMB_SEGMENTS
            p = limb_point(u, sign)
            # Cross-section plane: X and the limb normal in the YZ plane.
            tangent = (limb_point(min(1.0, u + 1e-3), sign) - limb_point(max(0.0, u - 1e-3), sign)).normalized()
            normal = Vector((0, 1, 0)) - tangent * tangent.dot(Vector((0, 1, 0)))
            normal.normalize()
            w = LIMB_WIDTH[0] + (LIMB_WIDTH[1] - LIMB_WIDTH[0]) * u
            t = LIMB_THICKNESS[0] + (LIMB_THICKNESS[1] - LIMB_THICKNESS[0]) * u
            cur = ring(bm, p, w * 0.5, t * 0.5, normal)
            if prev is not None:
                bridge(bm, prev, cur, 0) if sign > 0 else bridge(bm, cur, prev, 0)
            prev = cur
        cap(bm, prev, 0, reverse=sign > 0)
    # Riser body; the open limb roots end inside it.
    riser_top = ring(bm, Vector((0, 0, RISER_HALF)), RISER_RADIUS, RISER_RADIUS * 1.2, Vector((0, 1, 0)))
    bridge(bm, bottom, riser_top, 1)
    cap(bm, bottom, 1, reverse=True)
    cap(bm, riser_top, 1)

    mesh = bpy.data.meshes.new("Bow")
    bm.normal_update()
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
    bm.to_mesh(mesh)
    bm.free()
    mesh.materials.append(material("BowLimb", ICE_BLUE))
    mesh.materials.append(material("BowGrip", GRIP))
    for poly in mesh.polygons:
        poly.use_smooth = poly.material_index == 0
    return replace_object("Bow", mesh)


def build_arrow():
    bm = bmesh.new()
    tail_y = ARROW_LENGTH * 0.5
    head_tip_y = -ARROW_LENGTH * 0.5
    head_base_y = head_tip_y + HEAD_LENGTH
    shaft_end_y = head_base_y - 0.02  # the shaft runs into the head a little

    # Shaft: a thin cylinder along Y (material 1, white).
    a = ring(bm, Vector((0, tail_y, 0)), SHAFT_RADIUS, SHAFT_RADIUS, Vector((0, 0, 1)))
    b = ring(bm, Vector((0, shaft_end_y, 0)), SHAFT_RADIUS, SHAFT_RADIUS, Vector((0, 0, 1)))
    bridge(bm, b, a, 1)
    cap(bm, a, 1)
    cap(bm, b, 1, reverse=True)

    # Head: a diamond (two square pyramids) whose widest point is 30% from its base (material 0, blue).
    widest_y = head_base_y - HEAD_LENGTH * 0.3
    h = HEAD_WIDTH * 0.5
    back = bm.verts.new((0, head_base_y, 0))
    front = bm.verts.new((0, head_tip_y, 0))
    mid = [bm.verts.new((h, widest_y, 0)), bm.verts.new((0, widest_y, h)),
           bm.verts.new((-h, widest_y, 0)), bm.verts.new((0, widest_y, -h))]
    for k in range(4):
        m0, m1 = mid[k], mid[(k + 1) % 4]
        bm.faces.new((front, m0, m1)).material_index = 0
        bm.faces.new((back, m1, m0)).material_index = 0

    mesh = bpy.data.meshes.new("Arrow")
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
    bm.to_mesh(mesh)
    bm.free()
    mesh.materials.append(material("ArrowHead", ARROW_HEAD))
    mesh.materials.append(material("ArrowShaft", ARROW_SHAFT))
    for poly in mesh.polygons:
        poly.use_smooth = poly.material_index == 1
    return replace_object("Arrow", mesh)


def main():
    # Both stay at the world origin: the cook (--pivot object) keeps each object's world placement.
    bow = build_bow()
    arrow = build_arrow()
    print(f"built Bow ({len(bow.data.vertices)} verts) and Arrow ({len(arrow.data.vertices)} verts)")


if not globals().get("BOW_MODEL_LIBRARY", False):  # author_bow.py loads this file only for its functions
    main()
