"""Soulgem cook: .blend -> .sgm (Soulgem Mesh v1).

Runs inside Blender (headless):

    blender -b --factory-startup --python-exit-code 1 Model.blend \
        --python soulgem_cook.py -- --out Model.sgm [--objects A,B] [--pivot feet] [--forward=-Y] [--scale 1.0]

What it does, in order:
  1. Evaluates the depsgraph, so modifiers (mirror, subdivision, ...) are applied exactly as Blender shows them.
  2. Triangulates (loop triangles) and reads per-corner normals, which keeps sharp edges / custom normals.
  3. Converts Blender space (right-handed, +Z up, -Y forward) into engine space
     (left-handed, +Y up, +Z forward) and reverses triangle winding to match it.
  4. Welds identical (position, normal) corners, groups triangles by material into submeshes.
  5. Writes the binary layout described in Tools/Soulgem/include/Soulgem/SgmFormat.h.

The struct formats below must stay byte-identical to SgmFormat.h (its static_asserts pin the sizes).
"""

import argparse
import os
import struct
import sys
import zlib

import bpy
import numpy as np

SGM_MAGIC = 0x4D454753  # "SGEM"
SGM_VERSION_MAJOR = 1
SGM_VERSION_MINOR = 0
SGM_FLAG_INDEX32 = 1 << 0
SECTION_ALIGNMENT = 16
MAX_NAME_LENGTH = 40

HEADER_FORMAT = "<IHHIIIIII3f3fQQQQII"  # SgmHeader, 96 bytes
VERTEX_DTYPE = np.dtype([("position", "<f4", 3), ("normal", "<f4", 3)])  # SgmVertex, 24 bytes
SUBMESH_FORMAT = "<II4f40s"  # SgmSubmesh, 64 bytes

assert struct.calcsize(HEADER_FORMAT) == 96
assert VERTEX_DTYPE.itemsize == 24
assert struct.calcsize(SUBMESH_FORMAT) == 64

# Blender (x, y, z) -> engine (x', y', z'). Swapping Y/Z turns +Z-up into +Y-up and flips handedness.
# With the model facing -Y in Blender, a further 180-degree turn about up makes it face engine +Z.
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
    parser.add_argument("--pivot", choices=("object", "feet", "center"), default="object",
                        help="object: keep world origin; feet: bounds bottom-center at origin; center: bounds center")
    parser.add_argument("--forward", choices=tuple(AXIS_MATRICES), default="-Y",
                        help="axis the model faces in Blender, written --forward=-Y; it will face engine +Z")
    parser.add_argument("--scale", type=float, default=1.0, help="uniform scale applied after conversion")
    return parser.parse_args(argv)


def select_objects(names):
    if names:
        wanted = [n.strip() for n in names.split(",") if n.strip()]
        missing = [n for n in wanted if n not in bpy.data.objects]
        if missing:
            raise CookError(f"objects not found: {', '.join(missing)}")
        objects = [bpy.data.objects[n] for n in wanted]
    else:
        scene = bpy.context.scene
        objects = [o for o in scene.objects if o.type == "MESH" and not o.hide_render]
    objects = [o for o in objects if o.type == "MESH"]
    if not objects:
        raise CookError("no mesh objects to cook")
    return sorted(objects, key=lambda o: o.name)  # deterministic output regardless of outliner order


def material_color(material):
    """Linear RGBA base color: Principled BSDF input if present, else the viewport color, else white."""
    if material is None:
        return (1.0, 1.0, 1.0, 1.0)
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
                return (float(r), float(g), float(b), a)
    return tuple(float(c) for c in material.diffuse_color)


def read_corner_normals(mesh, corner_count):
    normals = np.empty(corner_count * 3, dtype=np.float32)
    if hasattr(mesh, "corner_normals"):  # Blender 4.1+
        mesh.corner_normals.foreach_get("vector", normals)
    else:
        mesh.calc_normals_split()
        mesh.loops.foreach_get("normal", normals)
    return normals.reshape(-1, 3)


def extract(objects, axis):
    """Returns per-corner positions/normals (engine space) and per-triangle global material ids."""
    depsgraph = bpy.context.evaluated_depsgraph_get()
    material_keys = []  # global material list, index = submesh slot
    material_lookup = {}
    positions, normals, tri_materials, tri_corners = [], [], [], []
    corner_base = 0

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

            world = np.array(obj.matrix_world, dtype=np.float64)
            linear = world[:3, :3]
            normal_matrix = np.linalg.inv(linear).T  # correct for non-uniform object scale

            corner_pos = co[loop_vertex] @ linear.T + world[:3, 3]
            corner_nrm = corner_normals @ normal_matrix.T

            positions.append(corner_pos @ axis.T)
            normals.append(corner_nrm @ axis.T)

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
            tri_materials.append(np.asarray(slot_to_global, dtype=np.int32)[local_mat])

            tri_corners.append(loops.reshape(-1, 3) + corner_base)
            corner_base += len(mesh.loops)
        finally:
            evaluated.to_mesh_clear()

    if not tri_corners:
        raise CookError("selected objects contain no faces")

    return (np.concatenate(positions), np.concatenate(normals), np.concatenate(tri_corners),
            np.concatenate(tri_materials), material_keys)


def apply_pivot(positions, pivot):
    lo, hi = positions.min(axis=0), positions.max(axis=0)
    if pivot == "feet":
        offset = np.array([(lo[0] + hi[0]) * 0.5, lo[1], (lo[2] + hi[2]) * 0.5])
    elif pivot == "center":
        offset = (lo + hi) * 0.5
    else:
        offset = np.zeros(3)
    return positions - offset


def build_mesh(positions, normals, tri_corners, tri_materials):
    lengths = np.linalg.norm(normals, axis=1, keepdims=True)
    normals = np.divide(normals, lengths, out=np.zeros_like(normals), where=lengths > 1e-12)

    # Engine front faces are clockwise; the handedness flip above mirrored Blender's CCW faces,
    # so swapping two corners restores outward-facing triangles.
    tri_corners = tri_corners[:, [0, 2, 1]]

    # Group triangles by material (stable keeps the authoring order inside each submesh).
    order = np.argsort(tri_materials, kind="stable")
    tri_corners = tri_corners[order]
    tri_materials = tri_materials[order]

    # Weld corners that are bit-identical in (position, normal); keep first-use order for vertex cache locality.
    corners = np.empty(len(positions), dtype=VERTEX_DTYPE)
    corners["position"] = positions.astype(np.float32)
    corners["normal"] = normals.astype(np.float32)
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
        name, color = material_keys[int(material_id)]
        encoded = name.encode("utf-8")[:MAX_NAME_LENGTH - 1]
        submeshes.append(struct.pack(SUBMESH_FORMAT, int(tri_ids[0]) * 3, len(tri_ids) * 3, *color, encoded))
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


def write_sgm(path, vertices, indices, submeshes):
    index32 = len(vertices) > 0xFFFF
    index_array = indices.astype("<u4" if index32 else "<u2")
    header_size = struct.calcsize(HEADER_FORMAT)

    vertex_offset = align(header_size)
    index_offset = align(vertex_offset + vertices.nbytes)
    submesh_offset = align(index_offset + index_array.nbytes)
    file_size = submesh_offset + sum(len(s) for s in submeshes)

    positions = vertices["position"]
    header = struct.pack(
        HEADER_FORMAT, SGM_MAGIC, SGM_VERSION_MAJOR, SGM_VERSION_MINOR, header_size,
        SGM_FLAG_INDEX32 if index32 else 0, len(vertices), VERTEX_DTYPE.itemsize, len(index_array), len(submeshes),
        *positions.min(axis=0).tolist(), *positions.max(axis=0).tolist(),
        vertex_offset, index_offset, submesh_offset, file_size, source_crc32(), 0)

    blob = bytearray(file_size)
    blob[0:header_size] = header
    blob[vertex_offset:vertex_offset + vertices.nbytes] = vertices.tobytes()
    blob[index_offset:index_offset + index_array.nbytes] = index_array.tobytes()
    cursor = submesh_offset
    for submesh in submeshes:
        blob[cursor:cursor + len(submesh)] = submesh
        cursor += len(submesh)

    os.makedirs(os.path.dirname(os.path.abspath(path)), exist_ok=True)
    temp_path = path + ".tmp"
    with open(temp_path, "wb") as f:
        f.write(blob)
    os.replace(temp_path, path)  # atomic: a failed cook never leaves a half-written .sgm behind


def main():
    args = parse_args()
    objects = select_objects(args.objects)

    positions, normals, tri_corners, tri_materials, material_keys = extract(objects, AXIS_MATRICES[args.forward])
    positions = apply_pivot(positions * args.scale, args.pivot)
    vertices, indices, tri_materials = build_mesh(positions, normals, tri_corners, tri_materials)
    submeshes = build_submeshes(tri_materials, material_keys)
    write_sgm(args.out, vertices, indices, submeshes)

    size = vertices["position"].max(axis=0) - vertices["position"].min(axis=0)
    log(f"cooked {len(objects)} object(s) -> {args.out}")
    log(f"  {len(vertices)} vertices, {len(indices) // 3} triangles, {len(submeshes)} submesh(es), "
        f"size {size[0]:.2f} x {size[1]:.2f} x {size[2]:.2f} m")


if __name__ == "__main__":
    try:
        main()
    except CookError as error:
        log(f"error: {error}")
        sys.exit(1)
