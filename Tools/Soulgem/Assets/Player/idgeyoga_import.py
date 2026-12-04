"""Shared import step for the idgeyoga Sketchfab character exports (Sayaka, Mami): .glb -> <Name>.blend for the cook.

Both models come from the same exporter ("Sayaka Miki - 3D Model", "Mami Tomoe - 3D Model" by idgeyoga, CC-BY-4.0;
credit the author wherever the game ships) and share its quirks, so each character's author_import.py only describes
itself (an ImportSpec) and calls run(); its verify_import.py calls verify(). Neither script writes bytecode next to
the assets.

What run() does:
  1. Imports the .glb with the skin's bind pose (a T-pose) as the rest pose (Blender converts glTF +Y up / +Z front
     into +Z up / -Y front, so the cook uses --forward=-Y like Madoka).
  2. Renames the clips "armature|attack_01" -> "<prefix>Attack01" and drops the export's bind-reset key at frame 0 of
     every clip (trim_bind_keys).
  2b. The importer bridges the export's two rests with hidden static pose values (the hips ~1000 units down):
     the location offsets go into the rest pose, so the bind stands on the floor (relocate_rest), and the rotations
     are keyed into every clip (bake_static_pose). verify() checks every clip still deforms identically.
  3. Sizes the character standing in the idle clip (first frame) to the spec's height, feet centred on the origin,
     then removes the Sketchfab empty chain and applies its transform to the rig (the export nests FBX unit scales,
     and the cook needs an unscaled armature; location keys are rescaled to match). Cook with --pivot object.
  4. Replaces the unlit (KHR_materials_unlit) materials with a Principled BSDF that samples the same texture, and
     sets the Base Color default to the texture's mean colour (soulgem_cook.material_color reads that default;
     --palette-from-materials reads the texture itself).
  5. Writes the embedded textures to the spec's textures folder and links them from there instead of packing them.
"""

import argparse
import dataclasses
import os
import re
import sys

import bpy
import numpy as np

FIRST_POSE_FRAME = 0.96  # frames at the import's 24 fps (= 1/25 s): first real key of every clip, see trim_bind_keys


@dataclasses.dataclass
class ImportSpec:
    name: str             # "Sayaka": log tag and texture file prefix (<name>_<material>.png)
    clip_prefix: str      # imported clips are renamed "<clip_prefix><Clip>" ("S_Idle")
    target_height: float  # m, standing in the idle clip, feet to the top of the hair
    glb: str
    out: str              # the .blend to write
    textures: str         # folder the embedded textures are written to

    @property
    def idle_clip(self):
        return self.clip_prefix + "Idle"


def log(message):
    print(f"[idgeyoga_import] {message}", flush=True)


def parse_args(spec):
    """The spec with --glb / --out / --textures from the command line (after Blender's '--') applied."""
    argv = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []
    parser = argparse.ArgumentParser(prog=f"author_import ({spec.name})")
    parser.add_argument("--glb", default=spec.glb)
    parser.add_argument("--out", default=spec.out)
    parser.add_argument("--textures", default=spec.textures)
    args = parser.parse_args(argv)
    return dataclasses.replace(spec, glb=args.glb, out=args.out, textures=args.textures)


def clear_scene():
    for collection in (bpy.data.objects, bpy.data.meshes, bpy.data.materials, bpy.data.images,
                       bpy.data.actions, bpy.data.armatures, bpy.data.cameras, bpy.data.lights):
        for block in list(collection):
            collection.remove(block)


def clip_name(action_name, prefix):
    """'armature|attack_jump_01' -> '<prefix>AttackJump01'."""
    base = action_name.split("|")[-1]
    return prefix + "".join(part[:1].upper() + part[1:] for part in re.split(r"[_\s]+", base) if part)


def world_bounds(objects, rest):
    """World-space bounds of the evaluated meshes: bind pose (armatures in REST) or the current frame's pose."""
    armatures = [o for o in bpy.data.objects if o.type == "ARMATURE"]
    saved = [a.data.pose_position for a in armatures]
    for a in armatures:
        a.data.pose_position = "REST" if rest else "POSE"
    bpy.context.view_layer.update()
    depsgraph = bpy.context.evaluated_depsgraph_get()
    points = []
    for obj in objects:
        evaluated = obj.evaluated_get(depsgraph)
        mesh = evaluated.to_mesh()
        co = np.empty(len(mesh.vertices) * 3, dtype=np.float64)
        mesh.vertices.foreach_get("co", co)
        co = co.reshape(-1, 3)
        m = np.array(evaluated.matrix_world, dtype=np.float64)
        points.append(co @ m[:3, :3].T + m[:3, 3])
        evaluated.to_mesh_clear()
    for a, mode in zip(armatures, saved):
        a.data.pose_position = mode
    allpts = np.concatenate(points)
    return allpts.min(axis=0), allpts.max(axis=0)


def flatten(armature, meshes):
    """Removes the Sketchfab empty chain and bakes its transform into the rig, so the armature's world matrix is
    the identity.

    The export nests FBX unit scales (x0.01, x100, ...) on empties: the armature ends up with a uniform world scale,
    and the cook needs rigid bone transforms (root bone = armature world * bone). Applying the transform scales the
    rest bones; pose locations are in armature units too, so every location key is scaled by the same factor.
    """
    world = armature.matrix_world.copy()
    scale = world.to_scale()
    if max(scale) - min(scale) > 1e-4 * max(scale):
        raise RuntimeError(f"armature world scale is not uniform: {tuple(scale)}")
    k = scale[0]

    for obj in [armature, *meshes]:
        matrix = obj.matrix_world.copy()
        obj.parent = None
        obj.matrix_world = matrix
    for obj in list(bpy.data.objects):
        if obj.type == "EMPTY":
            bpy.data.objects.remove(obj)
    bpy.context.view_layer.update()

    bpy.ops.object.select_all(action="DESELECT")
    for obj in [armature, *meshes]:
        obj.select_set(True)
    bpy.context.view_layer.objects.active = armature
    bpy.ops.object.transform_apply(location=True, rotation=True, scale=True)

    keys = 0
    for action in bpy.data.actions:
        for fcurve in action_fcurves(action):
            if fcurve.data_path.endswith(".location"):
                for point in fcurve.keyframe_points:
                    point.co[1] *= k
                    point.handle_left[1] *= k
                    point.handle_right[1] *= k
                    keys += 1
    # transform_apply also scaled the current pose's locations: reset it, the actions drive the pose.
    for pb in armature.pose.bones:
        pb.location = (0.0, 0.0, 0.0)
    bpy.context.view_layer.update()
    log(f"applied rig transform (scale x{k:.6f}) to the armature and {len(meshes)} meshes, {keys} location keys")


def action_fcurves(action):
    """F-curves of an action, layered (4.4+) or legacy API (same as soulgem_cook.action_fcurves)."""
    if hasattr(action, "layers"):
        for layer in action.layers:
            for strip in layer.strips:
                for channelbag in getattr(strip, "channelbags", []):
                    yield from channelbag.fcurves
    else:
        yield from action.fcurves


def trim_bind_keys(action):
    """Drops the export's bind-reset key from the start of a clip and shifts the clip to start at frame 0.

    Every clip in these exports starts with a key at frame 0 that snaps the rig back toward its bind pose
    (Program location ~-10.2 -> hips on the floor, body folded to ~0.8 m); the real first pose is keyed at
    FIRST_POSE_FRAME (1/25 s). Channels without a key there get one with their value at that frame, so nothing
    shifts when the earlier keys go. A clip that is a single pose (Fall, Guard, Jump, PreJump) is held for one frame
    so the cook still keeps it.
    """
    t0 = FIRST_POSE_FRAME
    fcurves = list(action_fcurves(action))
    end = max(p.co[0] for fc in fcurves for p in fc.keyframe_points)
    for fc in fcurves:
        points = fc.keyframe_points
        if not any(abs(p.co[0] - t0) < 1e-3 for p in points):
            points.insert(t0, fc.evaluate(t0), options={"FAST"})
        for p in sorted((p for p in points if p.co[0] < t0 - 1e-3), key=lambda p: -p.co[0]):
            points.remove(p, fast=True)
        for p in points:
            p.co[0] -= t0
            p.handle_left[0] -= t0
            p.handle_right[0] -= t0
        if end - t0 < 1e-3:  # single pose: hold it for one frame
            p = points[0]
            points.insert(1.0, p.co[1], options={"FAST"})
        fc.update()
    action.use_frame_range = False  # the cook reads frame_range: derive it from the trimmed keys


IDENTITY_POSE = {"location": (0.0, 0.0, 0.0), "rotation_quaternion": (1.0, 0.0, 0.0, 0.0), "scale": (1.0, 1.0, 1.0)}


def read_static_pose(armature):
    """Pose values the importer leaves on the rig: [(bone, property, value)] for every non-identity channel.

    With the bind-pose rest, the export's node-vs-bind difference ends up here, not in the clips: the hips and the
    lower spine sit ~1000 units above the rig root in the bind pose and a static location of about (0, -1010, -22.5)
    brings them back down. The cook samples the evaluated pose, so these values matter, but they are invisible state.
    """
    static = []
    for pb in armature.pose.bones:
        pb.rotation_mode = "QUATERNION"
        for prop, rest in IDENTITY_POSE.items():
            value = tuple(getattr(pb, prop))
            if max(abs(a - b) for a, b in zip(value, rest)) > 1e-6:
                static.append((pb.name, prop, value))
    return static


def set_pose(armature, values):
    for pb in armature.pose.bones:
        for prop, rest in IDENTITY_POSE.items():
            setattr(pb, prop, rest)
    for bone, prop, value in values:
        setattr(armature.pose.bones[bone], prop, value)
    bpy.context.view_layer.update()


def relocate_rest(armature, meshes, static):
    """Moves the static location offsets into the rest pose, so the bind pose stands where the clips put the model.

    Poses the rig with the static locations only (pure translations of whole sub-trees), bakes that into the meshes
    (apply + re-add the Armature modifier), applies the pose as the new rest pose, and subtracts the same offsets from
    the location keys (a location key is relative to the bone's rest, whose orientation did not change). Returns the
    channels still static (rotations), which bake_static_pose keys into the clips.
    """
    locations = {bone: value for bone, prop, value in static if prop == "location"}
    set_pose(armature, [(b, "location", v) for b, v in locations.items()])

    for mesh in meshes:
        modifier = next(m for m in mesh.modifiers if m.type == "ARMATURE")
        name, target = modifier.name, modifier.object
        groups, envelopes = modifier.use_vertex_groups, modifier.use_bone_envelopes
        bpy.context.view_layer.objects.active = mesh
        bpy.ops.object.modifier_apply(modifier=name)
        modifier = mesh.modifiers.new(name, "ARMATURE")
        modifier.object = target
        modifier.use_vertex_groups = groups
        modifier.use_bone_envelopes = envelopes

    bpy.context.view_layer.objects.active = armature
    bpy.ops.object.mode_set(mode="POSE")
    bpy.ops.pose.armature_apply(selected=False)
    bpy.ops.object.mode_set(mode="OBJECT")

    for action in bpy.data.actions:
        for fc in action_fcurves(action):
            if not fc.data_path.endswith(".location") or not fc.data_path.startswith('pose.bones["'):
                continue
            offset = locations.get(fc.data_path.split('"')[1])
            if offset is None:
                continue
            d = offset[fc.array_index]
            for point in fc.keyframe_points:
                point.co[1] -= d
                point.handle_left[1] -= d
                point.handle_right[1] -= d
    set_pose(armature, [])
    log(f"moved {len(locations)} static location offset(s) into the rest pose: {', '.join(locations)}")
    return [entry for entry in static if entry[1] != "location"]


def bake_static_pose(armature, static):
    """Keys the remaining static pose values into every clip that does not key them, then resets the pose, so each
    clip is complete on its own (anyone resetting the pose would otherwise silently change every clip)."""
    anim = armature.animation_data or armature.animation_data_create()
    baked = 0
    for action in bpy.data.actions:
        anim.action = action
        if action.slots:
            anim.action_slot = action.slots[0]
        keyed = {(fc.data_path, fc.array_index) for fc in action_fcurves(action)}
        for bone, prop, value in static:
            path = f'pose.bones["{bone}"].{prop}'
            for i, v in enumerate(value):
                if (path, i) in keyed:
                    continue
                fc = action.fcurve_ensure_for_datablock(armature, path, index=i, group_name=bone)
                fc.keyframe_points.insert(0.0, v, options={"FAST"})
                baked += 1
    anim.action = None
    set_pose(armature, [])
    log(f"keyed {len(static)} static pose channel(s) into the clips ({baked} curves): "
        + ", ".join(f"{b}.{p}" for b, p, _ in static))


def image_mean_color(image):
    """Mean linear RGB of the opaque texels (alpha > 0.5)."""
    pixels = np.empty(image.size[0] * image.size[1] * 4, dtype=np.float32)
    image.pixels.foreach_get(pixels)
    pixels = pixels.reshape(-1, 4)
    opaque = pixels[pixels[:, 3] > 0.5]
    rgb = (opaque if len(opaque) else pixels)[:, :3].mean(axis=0)
    # Blender stores sRGB images' pixels in their sRGB encoding; Base Color is linear.
    if image.colorspace_settings.name.lower().startswith("srgb"):
        rgb = np.where(rgb <= 0.04045, rgb / 12.92, ((rgb + 0.055) / 1.055) ** 2.4)
    return [float(c) for c in rgb]


def rebuild_material(material, textures_dir, texture_prefix):
    tree = material.node_tree
    image_node = next((n for n in tree.nodes if n.type == "TEX_IMAGE" and n.image is not None), None)
    image = image_node.image if image_node else None
    if image is not None:
        # The .glb embeds PNGs: write their original bytes (lossless) and link the file instead.
        path = os.path.join(textures_dir, f"{texture_prefix}_{material.name}.png")
        if image.packed_file is None:
            raise RuntimeError(f"material '{material.name}': texture '{image.name}' is not embedded")
        with open(path, "wb") as f:
            f.write(image.packed_file.data)
        bpy.data.images.remove(image)
        image = bpy.data.images.load(path, check_existing=False)  # absolute; made relative on save
        image.name = os.path.basename(path)

    tree.nodes.clear()
    out = tree.nodes.new("ShaderNodeOutputMaterial")
    bsdf = tree.nodes.new("ShaderNodeBsdfPrincipled")
    sockets = {s.identifier: s for s in bsdf.inputs}
    sockets["Roughness"].default_value = 0.8
    tree.links.new(bsdf.outputs[0], out.inputs[0])
    mean = (1.0, 1.0, 1.0)
    if image is not None:
        tex = tree.nodes.new("ShaderNodeTexImage")
        tex.image = image
        tree.links.new(tex.outputs["Color"], sockets["Base Color"])
        mean = image_mean_color(image)
    sockets["Base Color"].default_value = (*mean, 1.0)
    material.diffuse_color = (*mean, 1.0)
    log(f"material '{material.name}': texture {image.name if image else '-'}, "
        f"mean color ({mean[0]:.3f}, {mean[1]:.3f}, {mean[2]:.3f})")


def import_glb(glb, clip_prefix):
    """Imports the .glb, cleans the scene up and prepares the clips. Returns (armature, meshes, root empty)."""
    clear_scene()
    # Rest pose = the skin's bind pose (inverse bind matrices: a T-pose), as glTF skinning defines it. The glTF nodes'
    # own TRS (guess_original_bind_pose=False) is a running frame; the importer would have to skin the mesh into it
    # and rebind, which blends multi-bone vertices twice (up to 0.19 units off on ~3% of the vertices). The two rests
    # disagree by ~1000 units on the hips; the importer bridges that with static pose values (see rebase_rest).
    bpy.ops.import_scene.gltf(filepath=glb, guess_original_bind_pose=True)

    armatures = [o for o in bpy.data.objects if o.type == "ARMATURE"]
    if len(armatures) != 1:
        raise RuntimeError(f"expected one armature, found {len(armatures)}")
    armature = armatures[0]
    # The importer draws bones with a custom parentless "Icosphere" mesh object; the cook would take it for part of
    # the model.
    shapes = {pb.custom_shape for pb in armature.pose.bones if pb.custom_shape is not None}
    for pb in armature.pose.bones:
        pb.custom_shape = None
    for shape in shapes:
        data = shape.data
        bpy.data.objects.remove(shape)
        if data is not None and data.users == 0:
            bpy.data.meshes.remove(data)
    meshes = sorted((o for o in bpy.data.objects if o.type == "MESH"), key=lambda o: o.name)
    # The importer stacks every clip as an NLA track and leaves one assigned; the cook assigns actions itself. Clear
    # them before touching the pose, or the next depsgraph update writes a clip over it.
    anim = armature.animation_data or armature.animation_data_create()
    for track in list(anim.nla_tracks):
        anim.nla_tracks.remove(track)
    anim.action = None
    # The root is the armature's top ancestor (the Sketchfab_model empty), which every mesh shares.
    root = armature
    while root.parent is not None:
        root = root.parent
    for obj in meshes:
        top = obj
        while top.parent is not None:
            top = top.parent
        if top is not root:
            raise RuntimeError(f"mesh '{obj.name}' is not under '{root.name}'")

    # Snapshot first: renaming re-sorts bpy.data.actions, so iterating it live renames some clips twice.
    for action in list(bpy.data.actions):
        action.name = clip_name(action.name, clip_prefix)
        action.use_fake_user = True
        trim_bind_keys(action)
    log(f"{len(bpy.data.actions)} clips: {', '.join(sorted(a.name for a in bpy.data.actions))}")
    return armature, meshes, root


def rebase_rest(armature, meshes, static):
    """static = read_static_pose() right after import: into the rest pose (locations) and the clips (the rest)."""
    bake_static_pose(armature, relocate_rest(armature, meshes, static))


def assign_clip(armature, name):
    action = bpy.data.actions.get(name)
    if action is None:
        raise RuntimeError(f"no '{name}' clip")
    anim = armature.animation_data
    anim.action = action
    if action.slots:
        anim.action_slot = action.slots[0]
    return action


def normalize(armature, meshes, root, idle_clip, target_height):
    """Sizes and grounds the character standing in `idle_clip`, then flattens the rig (see flatten).

    target_height tall, feet centred on the origin. The cook uses --pivot object (this origin): the T-pose bind's
    bounds (arms out) would centre the model differently. Returns the world transform applied to the model (4x4).
    """
    idle = assign_clip(armature, idle_clip)
    bpy.context.scene.frame_set(int(idle.frame_range[0]))
    before = np.array(root.matrix_world, dtype=np.float64)
    lo, hi = world_bounds(meshes, rest=False)
    height = hi[2] - lo[2]
    factor = target_height / height
    root.scale = root.scale * factor
    bpy.context.view_layer.update()
    lo, hi = world_bounds(meshes, rest=False)
    root.location.x -= (lo[0] + hi[0]) * 0.5
    root.location.y -= (lo[1] + hi[1]) * 0.5
    root.location.z -= lo[2]
    bpy.context.view_layer.update()
    applied = np.array(root.matrix_world, dtype=np.float64) @ np.linalg.inv(before)
    flatten(armature, meshes)
    assign_clip(armature, idle_clip)
    bpy.context.scene.frame_set(int(idle.frame_range[0]))
    lo, hi = world_bounds(meshes, rest=False)
    log(f"idle height {height:.3f} -> {hi[2] - lo[2]:.3f} m (x{factor:.5f}), "
        f"bounds ({lo[0]:.2f}, {lo[1]:.2f}, {lo[2]:.2f}) .. ({hi[0]:.2f}, {hi[1]:.2f}, {hi[2]:.2f})")
    lo, hi = world_bounds(meshes, rest=True)
    log(f"rest (bind) bounds ({lo[0]:.2f}, {lo[1]:.2f}, {lo[2]:.2f}) .. ({hi[0]:.2f}, {hi[1]:.2f}, {hi[2]:.2f})")
    return applied


def run(spec):
    """The whole import: spec.glb -> spec.out (+ textures in spec.textures)."""
    armature, meshes, root = import_glb(spec.glb, spec.clip_prefix)
    rebase_rest(armature, meshes, read_static_pose(armature))
    normalize(armature, meshes, root, spec.idle_clip, spec.target_height)

    os.makedirs(spec.textures, exist_ok=True)
    for material in bpy.data.materials:
        if material.node_tree is not None:
            rebuild_material(material, spec.textures, spec.name)

    deform = sum(1 for b in armature.data.bones if b.use_deform)
    log(f"armature '{armature.name}': {len(armature.data.bones)} bones ({deform} deform), "
        f"meshes: {', '.join(o.name for o in meshes)}")

    os.makedirs(os.path.dirname(spec.out), exist_ok=True)
    bpy.ops.wm.save_as_mainfile(filepath=spec.out, relative_remap=True, compress=True)
    log(f"saved {spec.out}")


# ----- verify: the rig rework must leave every clip's deformation unchanged ------------------------------------

VERIFY_SAMPLES = 5      # poses per clip, evenly spaced over its frame range
VERIFY_TOLERANCE = 1e-4  # of the model's height (1.70 m -> 0.17 mm)


def deformed(armature, meshes):
    """{clip: (VERIFY_SAMPLES, vertices, 3)} world-space vertex positions."""
    scene = bpy.context.scene
    out = {}
    for action in sorted(bpy.data.actions, key=lambda a: a.name):
        assign_clip(armature, action.name)
        start, end = action.frame_range
        poses = []
        for k in range(VERIFY_SAMPLES):
            frame = start + (end - start) * k / (VERIFY_SAMPLES - 1)
            scene.frame_set(int(frame), subframe=frame - int(frame))
            depsgraph = bpy.context.evaluated_depsgraph_get()
            points = []
            for obj in meshes:
                evaluated = obj.evaluated_get(depsgraph)
                mesh = evaluated.to_mesh()
                co = np.empty(len(mesh.vertices) * 3)
                mesh.vertices.foreach_get("co", co)
                m = np.array(evaluated.matrix_world)
                points.append(co.reshape(-1, 3) @ m[:3, :3].T + m[:3, 3])
                evaluated.to_mesh_clear()
            poses.append(np.concatenate(points))
        out[action.name] = np.stack(poses)
    armature.animation_data.action = None
    return out


def compare(step, expected, actual, height):
    worst, name = max((float(np.abs(expected[n] - actual[n]).max()), n) for n in expected)
    ok = worst <= VERIFY_TOLERANCE * height
    print(f"[verify_import] {step}: {len(expected)} clips x {VERIFY_SAMPLES} poses, worst vertex difference "
          f"{worst / height * 100:.5f}% of height ({name}) -> {'OK' if ok else 'FAILED'}", flush=True)
    return ok


def verify(spec):
    """Checks run()'s rig rework against the importer's own result, without writing anything.

    The reference is the bind-pose rest plus the static pose values the importer leaves on the rig (standard glTF
    skinning, pose x inverse bind). rebase_rest must be invisible, normalize must be its one known similarity
    transform. Every clip is posed at VERIFY_SAMPLES frames and the deformed vertices compared after each step; exits
    non-zero if any vertex moves more than VERIFY_TOLERANCE (relative to the model's height).
    """
    armature, meshes, root = import_glb(spec.glb, spec.clip_prefix)
    static = read_static_pose(armature)  # before posing anything: clips overwrite the keyed channels
    reference = deformed(armature, meshes)
    extent = np.concatenate([p.reshape(-1, 3) for p in reference.values()])
    height = float(np.ptp(extent[:, 2]))

    set_pose(armature, static)
    rebase_rest(armature, meshes, static)
    ok = compare("rebase_rest", reference, deformed(armature, meshes), height)

    applied = normalize(armature, meshes, root, spec.idle_clip, spec.target_height)
    scale = float(np.cbrt(np.linalg.det(applied[:3, :3])))
    moved = {n: p @ applied[:3, :3].T + applied[:3, 3] for n, p in reference.items()}
    ok &= compare("normalize", moved, deformed(armature, meshes), height * scale)
    if not ok:
        sys.exit(1)
