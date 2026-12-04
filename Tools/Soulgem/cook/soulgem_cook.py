"""Soulgem cook: .blend -> .sgm (Soulgem Mesh v2: skinned mesh, skeleton, animation clips).

Runs inside Blender (headless):

    blender -b --factory-startup --python-exit-code 1 Model.blend \
        --python soulgem_cook.py -- --out Model.sgm [--objects A,B] [--pivot feet] [--forward=-Y] \
        [--scale 1.0] [--oneshot Jump,Attack] [--actions Idle,Walk,Jump,Attack] [--palette-texture Paint.png]

What it does, in order:
  1. Skeleton: the deform bones of the armature the meshes are bound to, parents before children.
  2. Bind pose: the armature is switched to REST, so vertices and bone matrices describe the bind pose.
  3. Skinning: per-vertex influences from vertex groups, top 4 by weight, unorm8 weights summing to 255.
  4. Clips: every action is sampled at a fixed 30 fps through the depsgraph (constraints, IK and modifiers
     are applied). Each bone is stored as a local translation + rotation relative to its parent bone.
     Horizontal root motion is removed, so gameplay code moves the character instead of the clip.
  5. Space: Blender (right-handed, +Z up, -Y forward) -> engine (left-handed, +Y up, +Z forward).
     The same similarity transform C = T(-s*offset) * S(s) * A is applied to vertices and bones, so skinning
     stays consistent. Triangle winding is reversed to match the engine's clockwise front faces.
  6. Writes the binary layout described in Tools/Soulgem/include/Soulgem/SgmFormat.h.

Math conventions: the cook works with column vectors (numpy, 4x4). Everything written to the file is
row-major with the row-vector convention (point * M), which is what DirectXMath and HLSL row_major expect.
Quaternions follow DirectXMath's XMMatrixRotationQuaternion exactly; the cook verifies that round trip.

The struct formats below must stay byte-identical to SgmFormat.h (the sizes are asserted at import).
"""

import argparse
import math
import os
import struct
import sys
import zlib

import bpy
import numpy as np

SGM_MAGIC = 0x4D454753  # "SGEM"
SGM_VERSION_MAJOR = 2
SGM_VERSION_MINOR = 2  # 1: SgmBone.bindHead, 2: SgmSubmesh.emissive
SGM_FLAG_INDEX32 = 1 << 0
SGM_CLIP_FLAG_LOOP = 1 << 0
SECTION_ALIGNMENT = 16
MAX_NAME_LENGTH = 36
MAX_BONE_NAME_LENGTH = 32
MAX_BONES = 256
CLIP_SAMPLE_RATE = 30
WEIGHT_SUM = 255
INFLUENCES = 4

HEADER_FORMAT = "<IHH" + "I" * 8 + "3f3f" + "Q" * 6 + "IIQ"  # SgmHeader, 128 bytes
VERTEX_DTYPE = np.dtype([("position", "<f4", 3), ("normal", "<f4", 3),
                         ("joints", "u1", 4), ("weights", "u1", 4)])  # SgmVertex, 32 bytes
SUBMESH_FORMAT = "<II4f36sf"                      # SgmSubmesh, 64 bytes (emissive in v2.2)
BONE_FORMAT = "<32si" + "3f" + "16f"            # SgmBone, 112 bytes (bindHead in v2.1)
CLIP_FORMAT = "<32sIIIIQQ"                        # SgmClip, 64 bytes
BONE_KEY_DTYPE = np.dtype([("translation", "<f4", 3), ("rotation", "<f4", 4), ("pad", "<f4")])  # 32 bytes

assert struct.calcsize(HEADER_FORMAT) == 128
assert VERTEX_DTYPE.itemsize == 32
assert struct.calcsize(SUBMESH_FORMAT) == 64
assert struct.calcsize(BONE_FORMAT) == 112
assert struct.calcsize(CLIP_FORMAT) == 64
assert BONE_KEY_DTYPE.itemsize == 32

# Blender (x, y, z) -> engine (x', y', z') as a 3x3 matrix. Swapping Y/Z turns +Z-up into +Y-up and flips
# handedness. With the model facing -Y in Blender, a further 180-degree turn about up makes it face engine +Z.
AXIS_MATRICES = {
    "-Y": np.array([[-1, 0, 0], [0, 0, 1], [0, -1, 0]], dtype=np.float64),
    "+Y": np.array([[1, 0, 0], [0, 0, 1], [0, 1, 0]], dtype=np.float64),
}


class CookError(RuntimeError):
    pass


def log(message):
    print(f"[Soulgem] {message}", flush=True)


def parse_args():
    argv = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []
    parser = argparse.ArgumentParser(prog="soulgem_cook", description="Cook a .blend scene into a .sgm mesh")
    parser.add_argument("--out", required=True, help="output .sgm path")
    parser.add_argument("--objects", default="", help="comma-separated object names (default: every renderable mesh)")
    parser.add_argument("--collections", default="",
                        help="comma-separated collection names; cooks their meshes, child collections included "
                             "(keeps render-only helpers such as fog volumes out of the game mesh)")
    parser.add_argument("--pivot", choices=("object", "feet", "center"), default="object",
                        help="object: keep world origin; feet: bind-pose bounds bottom-center at origin; center: bounds center")
    parser.add_argument("--forward", choices=tuple(AXIS_MATRICES), default="-Y",
                        help="axis the model faces in Blender, written --forward=-Y; it will face engine +Z")
    parser.add_argument("--scale", type=float, default=1.0, help="uniform scale applied after conversion")
    parser.add_argument("--oneshot", default="", help="comma-separated action names that do not loop (default: all loop)")
    parser.add_argument("--actions", default="",
                        help="comma-separated action names to cook (default: every action in the .blend)")
    parser.add_argument("--palette-texture", default="",
                        help="flat-colour texture (PNG) to bake into per-triangle material colours: each triangle "
                             "takes the palette colour under its UVs, one submesh per colour (no runtime textures)")
    parser.add_argument("--palette-from-materials", action="store_true",
                        help="like --palette-texture, but each material uses the image texture linked into its own "
                             "Base Color (models with one texture per material), reduced with the shaded-paint rule "
                             "(PaletteTexture); materials without one keep their plain colour")
    return parser.parse_args(argv)


# ----------------------------------------------------------------------------------------------- math helpers

def translate(v):
    m = np.eye(4)
    m[:3, 3] = v
    return m


def dx_rotation_matrix(q):
    """3x3 matrix exactly as DirectXMath's XMMatrixRotationQuaternion (row-vector convention)."""
    x, y, z, w = q
    return np.array([
        [1 - 2 * (y * y + z * z), 2 * (x * y + z * w), 2 * (x * z - y * w)],
        [2 * (x * y - z * w), 1 - 2 * (x * x + z * z), 2 * (y * z + x * w)],
        [2 * (x * z + y * w), 2 * (y * z - x * w), 1 - 2 * (x * x + y * y)],
    ])


def quat_from_dx_rotation(r):
    """Inverse of dx_rotation_matrix. `r` is a 3x3 rotation in the row-vector convention."""
    r00, r01, r02 = r[0]
    r10, r11, r12 = r[1]
    r20, r21, r22 = r[2]
    trace = r00 + r11 + r22
    if trace > 0.0:
        s = math.sqrt(trace + 1.0) * 2.0  # s = 4w
        w, x, y, z = 0.25 * s, (r12 - r21) / s, (r20 - r02) / s, (r01 - r10) / s
    elif r00 > r11 and r00 > r22:
        s = math.sqrt(1.0 + r00 - r11 - r22) * 2.0  # s = 4x
        w, x, y, z = (r12 - r21) / s, 0.25 * s, (r01 + r10) / s, (r02 + r20) / s
    elif r11 > r22:
        s = math.sqrt(1.0 + r11 - r00 - r22) * 2.0  # s = 4y
        w, x, y, z = (r20 - r02) / s, (r01 + r10) / s, 0.25 * s, (r12 + r21) / s
    else:
        s = math.sqrt(1.0 + r22 - r00 - r11) * 2.0  # s = 4z
        w, x, y, z = (r01 - r10) / s, (r02 + r20) / s, (r12 + r21) / s, 0.25 * s
    q = np.array([x, y, z, w])
    return q / np.linalg.norm(q)


def decompose_local(local):
    """Column-vector local transform (rigid) -> (translation, quaternion xyzw). Verifies the round trip."""
    rot = local[:3, :3]
    if not np.allclose(rot @ rot.T, np.eye(3), atol=1e-3) or abs(np.linalg.det(rot) - 1.0) > 1e-3:
        raise CookError("a bone pose contains scale or shear; only rigid bone transforms can be skinned")
    # Blender's float32 bone matrices carry ~1e-4 orthonormality noise (more after constraint chains such as
    # SpineA's copy-rotation). Project to the nearest rotation first, so the round trip below checks the
    # convention itself rather than that noise.
    u, _, vt = np.linalg.svd(rot)
    rot = u @ vt
    t = local[:3, 3].copy()
    q = quat_from_dx_rotation(rot.T)  # rot.T is the row-vector form
    rebuilt = dx_rotation_matrix(q).T
    if np.max(np.abs(rebuilt - rot)) > 1e-9:
        raise CookError("internal: quaternion round trip does not match DirectXMath convention")
    return t, q


# ----------------------------------------------------------------------------------------------- scene reading

def split_names(names):
    return [n.strip() for n in names.split(",") if n.strip()]


def select_objects(names, collections):
    if names and collections:
        raise CookError("--objects and --collections are mutually exclusive")
    if names:
        wanted = split_names(names)
        missing = [n for n in wanted if n not in bpy.data.objects]
        if missing:
            raise CookError(f"objects not found: {', '.join(missing)}")
        objects = [bpy.data.objects[n] for n in wanted]
    elif collections:
        wanted = split_names(collections)
        missing = [n for n in wanted if n not in bpy.data.collections]
        if missing:
            raise CookError(f"collections not found: {', '.join(missing)}")
        unique = {}
        for name in wanted:
            for obj in bpy.data.collections[name].all_objects:
                if not obj.hide_render:
                    unique[obj.name] = obj
        objects = list(unique.values())
    else:
        scene = bpy.context.scene
        objects = [o for o in scene.objects if o.type == "MESH" and not o.hide_render]
    objects = [o for o in objects if o.type == "MESH"]
    if not objects:
        raise CookError("no mesh objects to cook")
    return sorted(objects, key=lambda o: o.name)  # deterministic output regardless of outliner order


def find_armature(objects):
    armatures = set()
    for obj in objects:
        for modifier in obj.modifiers:
            if modifier.type == "ARMATURE" and modifier.object is not None:
                armatures.add(modifier.object)
    if len(armatures) > 1:
        names = ", ".join(sorted(a.name for a in armatures))
        raise CookError(f"meshes are bound to more than one armature: {names}")
    return next(iter(armatures), None)


def build_skeleton(armature):
    """Deform bones as a palette: parents before children, parent = nearest deform ancestor (-1 for roots)."""
    deform = {b.name: b for b in armature.data.bones if b.use_deform}
    if not deform:
        raise CookError(f"armature '{armature.name}' has no deform bones")

    def nearest_deform_ancestor(bone):
        parent = bone.parent
        while parent is not None and parent.name not in deform:
            parent = parent.parent
        return parent

    ordered, seen = [], set()

    def visit(bone):
        if bone.name in seen:
            return
        ancestor = nearest_deform_ancestor(bone)
        if ancestor is not None:
            visit(ancestor)
        seen.add(bone.name)
        ordered.append(bone)

    for bone in armature.data.bones:
        if bone.use_deform:
            visit(bone)
    if len(ordered) > MAX_BONES:
        raise CookError(f"{len(ordered)} deform bones; the palette holds at most {MAX_BONES}")

    index = {b.name: i for i, b in enumerate(ordered)}
    parents = []
    for bone in ordered:
        ancestor = nearest_deform_ancestor(bone)
        parents.append(index[ancestor.name] if ancestor is not None else -1)
    return ordered, parents


def material_color(material):
    """(linear RGBA, emissive) of a material.

    Principled BSDF: its Base Color input, lit (emissive 0). The engine has no textures yet, so a linked Base Color
    contributes only its unlinked default value: set that to the material's representative color.
    Otherwise an Emission shader: its color, unlit (emissive 1). Otherwise the viewport color, else white.
    """
    if material is None:
        return (1.0, 1.0, 1.0, 1.0), 0.0
    tree = getattr(material, "node_tree", None)
    if tree is not None:
        # Look nodes and sockets up by type/identifier: display names are localized.
        bsdf = next((n for n in tree.nodes if n.type == "BSDF_PRINCIPLED"), None)
        if bsdf is not None:
            sockets = {s.identifier: s for s in bsdf.inputs}
            base = sockets.get("Base Color")
            alpha = sockets.get("Alpha")
            if base is not None:
                r, g, b, _ = base.default_value
                a = float(alpha.default_value) if alpha is not None else 1.0
                return (float(r), float(g), float(b), a), 0.0
        emission = next((n for n in tree.nodes if n.type == "EMISSION"), None)
        if emission is not None:
            color = {s.identifier: s for s in emission.inputs}.get("Color")
            if color is not None:
                r, g, b, _ = color.default_value
                return (float(r), float(g), float(b), 1.0), 1.0
    return tuple(float(c) for c in material.diffuse_color), 0.0


def srgb_to_linear(c):
    c = np.asarray(c, dtype=np.float64)
    return np.where(c <= 0.04045, c / 12.92, ((c + 0.055) / 1.055) ** 2.4)


class PaletteTexture:
    """A hand-painted flat-colour texture reduced to a small palette, so the engine (no textures yet) can draw it
    as per-material colours.

    Palette: texels are binned on a 6-level-per-channel grid; every bin holding at least MIN_SHARE of the image is
    one palette colour (the mean of its texels). Anti-aliased edges between paint areas are thin, so they fall
    under the threshold and never become colours of their own.
    Triangles: sampled at the UV centroid and at three points pulled 60% toward each corner; the most common
    palette colour wins (the centroid breaks ties). A sliver that straddles a painted outline thus takes the
    colour it mostly covers instead of whatever lies exactly at its centre.

    With shaded=True (painted gradients, e.g. an anime character's texture) a colour between two others is real
    paint, not an edge blend: every bin holding at least SHADED_MIN_SHARE is kept, and a bin closer than
    SHADED_MERGE (sRGB distance) to a more common colour is merged into it instead.
    """

    LEVELS = 6
    MIN_SHARE = 0.003
    SHADED_MIN_SHARE = 0.004
    SHADED_MERGE = 0.08
    WEIGHTS = np.array([[1 / 3, 1 / 3, 1 / 3], [0.6, 0.2, 0.2], [0.2, 0.6, 0.2], [0.2, 0.2, 0.6]])

    def __init__(self, path, shaded=False):
        if not os.path.isfile(path):
            raise CookError(f"palette texture not found: {path}")
        image = bpy.data.images.load(path, check_existing=False)
        try:
            width, height = image.size
            if width == 0 or height == 0:
                raise CookError(f"palette texture is empty: {path}")
            pixels = np.empty(width * height * 4, dtype=np.float32)
            image.pixels.foreach_get(pixels)  # byte images: stored (sRGB) values / 255, rows bottom to top
        finally:
            bpy.data.images.remove(image)
        self.width, self.height = width, height
        self.texels = pixels.reshape(height, width, 4)[:, :, :3].astype(np.float64)

        flat = self.texels.reshape(-1, 3)
        bins = np.rint(flat * (self.LEVELS - 1)).astype(np.int64) @ np.array([self.LEVELS ** 2, self.LEVELS, 1])
        unique, inverse, counts = np.unique(bins, return_inverse=True, return_counts=True)
        share = self.SHADED_MIN_SHARE if shaded else self.MIN_SHARE
        keep = np.flatnonzero(counts >= share * len(flat))
        keep = keep[np.argsort(-counts[keep], kind="stable")]  # most painted colour first: stable submesh order
        inverse = inverse.reshape(-1)
        accepted = []
        for b in keep:
            candidate = flat[inverse == b].mean(axis=0)
            if shaded:
                if all(float(np.linalg.norm(candidate - p)) >= self.SHADED_MERGE for p in accepted):
                    accepted.append(candidate)
            # Long outlines leave enough anti-aliased texels to pass MIN_SHARE, but such a blend lies on the
            # segment between the two paints it mixes (white/black -> grey, blue/black -> navy): drop it.
            elif not any(self._on_segment(candidate, p, q) for i, p in enumerate(accepted) for q in accepted[i + 1:]):
                accepted.append(candidate)
        self.colors_srgb = np.array(accepted)
        if len(self.colors_srgb) == 0:
            raise CookError(f"palette texture has no dominant colours: {path}")
        log(f"palette texture {os.path.basename(path)} ({width}x{height}): {len(self.colors_srgb)} colours "
            + " ".join("#%02x%02x%02x" % tuple(int(round(v * 255)) for v in c) for c in self.colors_srgb))

    BLEND_TOLERANCE = 0.08  # sRGB distance from the segment between two paints that still counts as their blend

    @classmethod
    def _on_segment(cls, c, p, q):
        d = q - p
        t = float(np.clip(np.dot(c - p, d) / max(float(np.dot(d, d)), 1e-12), 0.0, 1.0))
        return float(np.linalg.norm(c - (p + t * d))) < cls.BLEND_TOLERANCE

    def color(self, index):
        r, g, b = srgb_to_linear(self.colors_srgb[index])
        return (float(r), float(g), float(b), 1.0)

    def classify(self, corner_uvs):
        """corner_uvs: (triangles, 3, 2) -> palette index per triangle."""
        points = np.einsum("sk,tkc->tsc", self.WEIGHTS, corner_uvs)  # (triangles, samples, 2)
        u = np.mod(points[..., 0], 1.0)
        v = np.mod(points[..., 1], 1.0)
        x = np.minimum((u * self.width).astype(np.int64), self.width - 1)
        y = np.minimum((v * self.height).astype(np.int64), self.height - 1)
        samples = self.texels[y, x]  # (triangles, samples, 3)
        distance = np.linalg.norm(samples[:, :, None, :] - self.colors_srgb[None, None, :, :], axis=-1)
        nearest = distance.argmin(axis=-1)  # (triangles, samples)
        # The centroid's vote weighs 1.5: it wins against one disagreeing corner sample (or three that all differ),
        # but two corner samples that agree outvote it.
        votes = np.zeros((len(nearest), len(self.colors_srgb)), dtype=np.float64)
        rows = np.arange(len(nearest))
        for s in range(nearest.shape[1]):
            np.add.at(votes, (rows, nearest[:, s]), 1.5 if s == 0 else 1.0)
        return votes.argmax(axis=1)


def read_corner_normals(mesh, corner_count):
    normals = np.empty(corner_count * 3, dtype=np.float32)
    if hasattr(mesh, "corner_normals"):  # Blender 4.1+
        mesh.corner_normals.foreach_get("vector", normals)
    else:
        mesh.calc_normals_split()
        mesh.loops.foreach_get("normal", normals)
    return normals.reshape(-1, 3)


def skin_vertices(obj, mesh, palette):
    """Top-4 bone influences per vertex, quantized to unorm8 summing to exactly 255."""
    count = len(mesh.vertices)
    joints = np.zeros((count, INFLUENCES), dtype=np.uint8)
    weights = np.zeros((count, INFLUENCES), dtype=np.uint8)
    if not palette:  # static mesh: the single synthetic root bone
        weights[:, 0] = WEIGHT_SUM
        return joints, weights, 0

    group_to_bone = {vg.index: palette[vg.name] for vg in obj.vertex_groups if vg.name in palette}
    unweighted = 0
    for vi, vertex in enumerate(mesh.vertices):
        influences = []
        for element in vertex.groups:
            bone = group_to_bone.get(element.group)
            if bone is not None and element.weight > 0.0:
                influences.append((element.weight, bone))
        influences.sort(key=lambda item: (-item[0], item[1]))
        influences = influences[:INFLUENCES]
        total = sum(w for w, _ in influences)
        if total <= 0.0:
            weights[vi, 0] = WEIGHT_SUM  # not driven by any deform bone: follow the root
            unweighted += 1
            continue
        quantized = [int(round(w / total * WEIGHT_SUM)) for w, _ in influences]
        quantized[0] += WEIGHT_SUM - sum(quantized)  # the rounding remainder goes to the largest weight
        for k, ((_, bone), q) in enumerate(zip(influences, quantized)):
            joints[vi, k] = bone
            weights[vi, k] = q
    return joints, weights, unweighted


def base_color_image_path(material):
    """Absolute file path of the image texture linked into the material's Principled Base Color, or None."""
    tree = getattr(material, "node_tree", None) if material is not None else None
    if tree is None:
        return None
    bsdf = next((n for n in tree.nodes if n.type == "BSDF_PRINCIPLED"), None)
    if bsdf is None:
        return None
    base = {s.identifier: s for s in bsdf.inputs}.get("Base Color")
    if base is None or not base.is_linked:
        return None
    node = base.links[0].from_node
    if node.type != "TEX_IMAGE" or node.image is None or not node.image.filepath:
        return None
    return os.path.normpath(bpy.path.abspath(node.image.filepath, library=node.image.library))


def extract(objects, axis, palette, texture_for=None):
    """Per-corner engine-space positions/normals (before scale and pivot), skinning and material ids.

    texture_for(material) -> PaletteTexture or None. Every triangle whose material has one (and whose object has a
    UV map) is split off its material into '<material>#<k>' carrying that texture's palette colour k; the rest keep
    their plain material colour.
    """
    depsgraph = bpy.context.evaluated_depsgraph_get()
    material_keys = []  # global material list, index = submesh slot
    material_lookup = {}
    positions, normals, tri_materials, tri_corners = [], [], [], []
    corner_joints, corner_weights = [], []
    corner_base = 0
    unweighted_total = 0

    for obj in objects:
        evaluated = obj.evaluated_get(depsgraph)
        mesh = evaluated.to_mesh()
        try:
            mesh.calc_loop_triangles()
            tri_count = len(mesh.loop_triangles)
            if tri_count == 0:
                continue

            loops = np.empty(tri_count * 3, dtype=np.int32)
            mesh.loop_triangles.foreach_get("loops", loops)
            local_mat = np.empty(tri_count, dtype=np.int32)
            mesh.loop_triangles.foreach_get("material_index", local_mat)

            loop_vertex = np.empty(len(mesh.loops), dtype=np.int32)
            mesh.loops.foreach_get("vertex_index", loop_vertex)
            co = np.empty(len(mesh.vertices) * 3, dtype=np.float32)
            mesh.vertices.foreach_get("co", co)
            co = co.reshape(-1, 3).astype(np.float64)
            corner_normals = read_corner_normals(mesh, len(mesh.loops)).astype(np.float64)

            vertex_joints, vertex_weights, unweighted = skin_vertices(obj, mesh, palette)
            unweighted_total += unweighted

            world = np.array(obj.matrix_world, dtype=np.float64)
            linear = world[:3, :3]
            normal_matrix = np.linalg.inv(linear).T  # correct for non-uniform object scale

            corner_pos = co[loop_vertex] @ linear.T + world[:3, 3]
            corner_nrm = corner_normals @ normal_matrix.T

            positions.append(corner_pos @ axis.T)
            normals.append(corner_nrm @ axis.T)
            corner_joints.append(vertex_joints[loop_vertex])
            corner_weights.append(vertex_weights[loop_vertex])

            # Map this object's material slots onto the global material list (shared materials merge).
            slot_to_global = []
            slots = obj.material_slots
            for slot_index in range(max(1, len(slots))):
                material = slots[slot_index].material if slot_index < len(slots) else None
                key = material.name if material is not None else ""
                if key not in material_lookup:
                    material_lookup[key] = len(material_keys)
                    material_keys.append((key, material_color(material)))
                slot_to_global.append(material_lookup[key])
            local_mat = np.clip(local_mat, 0, len(slot_to_global) - 1)
            global_mat = np.asarray(slot_to_global, dtype=np.int32)[local_mat]

            textures = []
            for slot_index in range(len(slot_to_global)):
                material = slots[slot_index].material if slot_index < len(slots) else None
                textures.append(texture_for(material) if texture_for is not None else None)
            uv_layer = mesh.uv_layers.active
            if any(t is not None for t in textures) and uv_layer is not None:
                uvs = np.empty(len(mesh.loops) * 2, dtype=np.float32)
                uv_layer.data.foreach_get("uv", uvs)
                corner_uvs = uvs.reshape(-1, 2).astype(np.float64)[loops.reshape(-1, 3)]
                baked = global_mat.copy()
                for slot_index, texture in enumerate(textures):
                    selected = np.flatnonzero(local_mat == slot_index)
                    if texture is None or len(selected) == 0:
                        continue
                    colors = texture.classify(corner_uvs[selected])
                    base_name = material_keys[slot_to_global[slot_index]][0]
                    for color_id in np.unique(colors):
                        key = f"{base_name}#{int(color_id)}"
                        if key not in material_lookup:
                            material_lookup[key] = len(material_keys)
                            material_keys.append((key, (texture.color(int(color_id)), 0.0)))
                        baked[selected[colors == color_id]] = material_lookup[key]
                global_mat = baked
            elif any(t is not None for t in textures):
                log(f"warning: '{obj.name}' has no UV map; it keeps its material colour")
            tri_materials.append(global_mat)

            tri_corners.append(loops.reshape(-1, 3) + corner_base)
            corner_base += len(mesh.loops)
        finally:
            evaluated.to_mesh_clear()

    if not tri_corners:
        raise CookError("selected objects contain no faces")
    if unweighted_total:
        log(f"warning: {unweighted_total} vertices are not driven by any deform bone; they follow the root")

    return (np.concatenate(positions), np.concatenate(normals), np.concatenate(corner_joints),
            np.concatenate(corner_weights), np.concatenate(tri_corners), np.concatenate(tri_materials),
            material_keys)


def pivot_offset(positions, pivot):
    """Pivot in unscaled engine space (bind pose). Scaling by s moves it to s * offset."""
    lo, hi = positions.min(axis=0), positions.max(axis=0)
    if pivot == "feet":
        return np.array([(lo[0] + hi[0]) * 0.5, lo[1], (lo[2] + hi[2]) * 0.5])
    if pivot == "center":
        return (lo + hi) * 0.5
    return np.zeros(3)


# ----------------------------------------------------------------------------------------------- animation

class Clip:
    def __init__(self, name, loop, keys):
        self.name = name
        self.loop = loop
        self.keys = keys  # structured array, shape (frameCount, boneCount)


def action_fcurves(action):
    """F-curves of an action, for both the layered (4.4+) and the legacy action API."""
    if hasattr(action, "layers"):
        for layer in action.layers:
            for strip in layer.strips:
                for channelbag in getattr(strip, "channelbags", []):
                    yield from channelbag.fcurves
    else:
        yield from action.fcurves


def action_bone_names(action):
    names = set()
    for fcurve in action_fcurves(action):
        path = fcurve.data_path
        if path.startswith('pose.bones["'):
            names.add(path.split('"')[1])
    return names


def sample_clips(armature, bones, parents, scene, to_engine, from_engine, oneshot, only=frozenset()):
    """Samples every action (or only the ones named in `only`) at a fixed 30 fps. Returns Clip objects in engine
    space, root motion removed."""
    fps = scene.render.fps / scene.render.fps_base
    arm_world = np.array(armature.matrix_world, dtype=np.float64)
    root = parents.index(-1)  # the first root in palette order drives the horizontal root motion
    anim = armature.animation_data if armature.animation_data is not None else armature.animation_data_create()
    original_action = anim.action
    armature_bones = {b.name for b in armature.data.bones}
    clips = []
    try:
        armature.data.pose_position = "POSE"
        missing_only = sorted(only - {a.name for a in bpy.data.actions})
        if missing_only:
            raise CookError(f"--actions names unknown action(s): {', '.join(missing_only)}")
        for action in sorted(bpy.data.actions, key=lambda a: a.name):
            if only and action.name not in only:
                continue
            start, end = action.frame_range
            if end <= start:
                continue
            targets = action_bone_names(action)
            missing = sorted(targets - armature_bones)
            if targets and len(missing) == len(targets):
                # Keyed for a different rig: it would bake to a static bind pose, so leave it out of the file.
                log(f"warning: action '{action.name}' animates none of the armature's bones "
                    f"(missing: {', '.join(missing[:4])}...); skipped")
                continue
            elif missing:
                log(f"warning: action '{action.name}' animates missing bones: {', '.join(missing)}")
            loop = action.name not in oneshot
            duration = (end - start) / fps
            count = max(1, round(duration * CLIP_SAMPLE_RATE)) + (0 if loop else 1)
            anim.action = action
            # Blender 4.4+ actions are slotted: the armature must be bound to the action's slot as well.
            if action.slots:
                anim.action_slot = action.slots[0]

            poses = []
            for k in range(count):
                frame = start + k * fps / CLIP_SAMPLE_RATE
                whole = math.floor(frame)
                scene.frame_set(whole, subframe=frame - whole)
                depsgraph = bpy.context.evaluated_depsgraph_get()
                arm_eval = armature.evaluated_get(depsgraph)
                poses.append([arm_world @ np.array(arm_eval.pose.bones[b.name].matrix, dtype=np.float64)
                              for b in bones])

            # Root motion: remove the horizontal (Blender X/Y) displacement of the root relative to frame 0.
            # Blender's Z is up, so the horizontal plane is X and Y here; the engine's XZ comes out of to_engine.
            base = poses[0][root][:3, 3].copy()
            keys = np.zeros((count, len(bones)), dtype=BONE_KEY_DTYPE)
            drift = None
            for f, mats in enumerate(poses):
                delta = mats[root][:3, 3] - base
                drift = delta
                delta[2] = 0.0
                strip = translate(-delta)
                engine = [to_engine @ (strip @ m) @ from_engine for m in mats]
                for i, parent in enumerate(parents):
                    local = engine[i] if parent < 0 else np.linalg.inv(engine[parent]) @ engine[i]
                    t, q = decompose_local(local)
                    keys["translation"][f, i] = t
                    keys["rotation"][f, i] = q
            clips.append(Clip(action.name, loop, keys))
            spread = float(np.abs(keys["rotation"] - keys["rotation"][0]).max())
            log(f"clip '{action.name}': {count} frames at {CLIP_SAMPLE_RATE} fps, "
                f"{'loop' if loop else 'one-shot'}, pose change {spread:.3f}, "
                f"root drift removed ({drift[0]:.2f}, {drift[1]:.2f}) m")
    finally:
        anim.action = original_action
    return clips


# ----------------------------------------------------------------------------------------------- mesh + file

def build_mesh(positions, normals, joints, weights, tri_corners, tri_materials):
    lengths = np.linalg.norm(normals, axis=1, keepdims=True)
    normals = np.divide(normals, lengths, out=np.zeros_like(normals), where=lengths > 1e-12)

    # Engine front faces are clockwise; the handedness flip above mirrored Blender's CCW faces,
    # so swapping two corners restores outward-facing triangles.
    tri_corners = tri_corners[:, [0, 2, 1]]

    # Group triangles by material (stable keeps the authoring order inside each submesh).
    order = np.argsort(tri_materials, kind="stable")
    tri_corners = tri_corners[order]
    tri_materials = tri_materials[order]

    # Weld corners that are bit-identical in (position, normal, skin); keep first-use order for cache locality.
    corners = np.empty(len(positions), dtype=VERTEX_DTYPE)
    corners["position"] = positions.astype(np.float32)
    corners["normal"] = normals.astype(np.float32)
    corners["joints"] = joints
    corners["weights"] = weights
    raw = corners.view(np.dtype((np.void, VERTEX_DTYPE.itemsize)))
    _, first_index, inverse = np.unique(raw, return_index=True, return_inverse=True)
    inverse = inverse.reshape(-1)
    rank = np.empty(len(first_index), dtype=np.int64)
    rank[np.argsort(first_index, kind="stable")] = np.arange(len(first_index))
    vertices = corners[np.sort(first_index)]
    indices = rank[inverse][tri_corners.reshape(-1)]
    return vertices, indices, tri_materials


def build_submeshes(tri_materials, material_keys):
    submeshes = []
    for material_id in np.unique(tri_materials):
        tri_ids = np.flatnonzero(tri_materials == material_id)
        name, (color, emissive) = material_keys[int(material_id)]
        encoded = name.encode("utf-8")[:MAX_NAME_LENGTH - 1]
        submeshes.append(struct.pack(SUBMESH_FORMAT, int(tri_ids[0]) * 3, len(tri_ids) * 3, *color, encoded,
                                     emissive))
    return submeshes


def align(value):
    return (value + SECTION_ALIGNMENT - 1) & ~(SECTION_ALIGNMENT - 1)


def source_crc32():
    path = bpy.data.filepath
    if not path or not os.path.isfile(path):
        return 0
    crc = 0
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            crc = zlib.crc32(chunk, crc)
    return crc & 0xFFFFFFFF


def write_sgm(path, vertices, indices, submeshes, bone_names, bone_parents, bind_heads, inverse_binds, clips):
    index32 = len(vertices) > 0xFFFF
    index_array = indices.astype("<u4" if index32 else "<u2")
    header_size = struct.calcsize(HEADER_FORMAT)

    bone_blob = b"".join(
        struct.pack(BONE_FORMAT, name.encode("utf-8")[:MAX_BONE_NAME_LENGTH], parent, *head.tolist(),
                    *ib.reshape(-1).tolist())
        for name, parent, head, ib in zip(bone_names, bone_parents, bind_heads, inverse_binds))
    submesh_blob = b"".join(submeshes)

    vertex_offset = align(header_size)
    index_offset = align(vertex_offset + vertices.nbytes)
    submesh_offset = align(index_offset + index_array.nbytes)
    bone_offset = align(submesh_offset + len(submesh_blob))
    clip_offset = align(bone_offset + len(bone_blob))
    cursor = align(clip_offset + len(clips) * struct.calcsize(CLIP_FORMAT))
    key_offsets = []
    for clip in clips:
        key_offsets.append(cursor)
        cursor = align(cursor + clip.keys.nbytes)
    file_size = cursor

    clip_blob = b"".join(
        struct.pack(CLIP_FORMAT, clip.name.encode("utf-8")[:MAX_BONE_NAME_LENGTH], clip.keys.shape[0],
                    clip.keys.shape[1], CLIP_SAMPLE_RATE, SGM_CLIP_FLAG_LOOP if clip.loop else 0, key_offset, 0)
        for clip, key_offset in zip(clips, key_offsets))

    positions = vertices["position"]
    header = struct.pack(
        HEADER_FORMAT, SGM_MAGIC, SGM_VERSION_MAJOR, SGM_VERSION_MINOR, header_size,
        SGM_FLAG_INDEX32 if index32 else 0, len(vertices), VERTEX_DTYPE.itemsize, len(index_array), len(submeshes),
        len(bone_names), len(clips),
        *positions.min(axis=0).tolist(), *positions.max(axis=0).tolist(),
        vertex_offset, index_offset, submesh_offset, bone_offset, clip_offset, file_size, source_crc32(), 0, 0)

    blob = bytearray(file_size)
    blob[0:header_size] = header
    blob[vertex_offset:vertex_offset + vertices.nbytes] = vertices.tobytes()
    blob[index_offset:index_offset + index_array.nbytes] = index_array.tobytes()
    blob[submesh_offset:submesh_offset + len(submesh_blob)] = submesh_blob
    blob[bone_offset:bone_offset + len(bone_blob)] = bone_blob
    blob[clip_offset:clip_offset + len(clip_blob)] = clip_blob
    for clip, key_offset in zip(clips, key_offsets):
        blob[key_offset:key_offset + clip.keys.nbytes] = clip.keys.tobytes()

    os.makedirs(os.path.dirname(os.path.abspath(path)), exist_ok=True)
    temp_path = path + ".tmp"
    with open(temp_path, "wb") as f:
        f.write(blob)
    os.replace(temp_path, path)  # atomic: a failed cook never leaves a half-written .sgm behind


def main():
    args = parse_args()
    scene = bpy.context.scene
    objects = select_objects(args.objects, args.collections)
    armature = find_armature(objects)
    axis = AXIS_MATRICES[args.forward]
    scale = args.scale

    if armature is not None:
        bones, parents = build_skeleton(armature)
        bone_names = [b.name for b in bones]
        palette = {name: i for i, name in enumerate(bone_names)}
        original_pose_position = armature.data.pose_position
        armature.data.pose_position = "REST"
        bpy.context.view_layer.update()
    else:
        bones, parents = [], [-1]
        bone_names, palette = ["Root"], {}
        original_pose_position = None

    if args.palette_texture and args.palette_from_materials:
        raise CookError("--palette-texture and --palette-from-materials are exclusive")
    texture_for = None
    if args.palette_texture:
        shared = PaletteTexture(os.path.abspath(args.palette_texture))
        texture_for = lambda material: shared  # noqa: E731  (one texture for every material)
    elif args.palette_from_materials:
        cache = {}

        def texture_for(material):
            path = base_color_image_path(material)
            if path is None:
                return None
            if path not in cache:
                cache[path] = PaletteTexture(path, shaded=True)
            return cache[path]
    positions_u, normals, joints, weights, tri_corners, tri_materials, material_keys = extract(objects, axis, palette,
                                                                                              texture_for)
    offset = pivot_offset(positions_u, args.pivot)

    # Similarity transform from Blender world space to the engine: C = T(-s*offset) * S(s) * A.
    to_engine = np.eye(4)
    to_engine[:3, :3] = scale * axis
    to_engine[:3, 3] = -scale * offset
    from_engine = np.linalg.inv(to_engine)
    positions = positions_u * scale - scale * offset

    vertices, indices, tri_materials = build_mesh(positions, normals, joints, weights, tri_corners, tri_materials)
    submeshes = build_submeshes(tri_materials, material_keys)

    if armature is not None:
        arm_world = np.array(armature.matrix_world, dtype=np.float64)
        inverse_binds, bind_heads = [], []
        for bone in bones:
            bind_world = arm_world @ np.array(bone.matrix_local, dtype=np.float64)
            bind_engine = to_engine @ bind_world @ from_engine
            inverse_binds.append(np.linalg.inv(bind_engine).T.astype(np.float32))  # row-major
            bind_heads.append((to_engine @ bind_world[:, 3])[:3].astype(np.float32))  # head = bone origin
        clips = sample_clips(armature, bones, parents, scene, to_engine, from_engine,
                             {n.strip() for n in args.oneshot.split(",") if n.strip()},
                             frozenset(n.strip() for n in args.actions.split(",") if n.strip()))
        armature.data.pose_position = original_pose_position
    else:
        inverse_binds = [np.eye(4, dtype=np.float32)]
        bind_heads = [np.zeros(3, dtype=np.float32)]
        clips = []

    write_sgm(args.out, vertices, indices, submeshes, bone_names, parents, bind_heads, inverse_binds, clips)

    size = vertices["position"].max(axis=0) - vertices["position"].min(axis=0)
    log(f"cooked {len(objects)} object(s) -> {args.out}")
    log(f"  {len(vertices)} vertices, {len(indices) // 3} triangles, {len(submeshes)} submesh(es), "
        f"{len(bone_names)} bones, {len(clips)} clip(s), size {size[0]:.2f} x {size[1]:.2f} x {size[2]:.2f} m")


if __name__ == "__main__":
    try:
        main()
    except CookError as error:
        log(f"error: {error}")
        sys.exit(1)
