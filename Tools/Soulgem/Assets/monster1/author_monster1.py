"""Procedurally builds the cut-paper familiars and saves each as its own .blend:

    --variant 1 (default) Monster1, the melee chaser (game::EnemyArchetypeId::Grunt)
    --variant 2           Monster2, the ranged one (EnemyArchetypeId::Ranged): the same familiar repainted, its
                          target rings yellow instead of blue and its tambourine body green instead of dark maroon

Both variants share the geometry, rig and motion below; only the colors and the names (object, materials, clip
prefix M1_ / M2_) differ.

Look: a cut-paper familiar. A round, dark maroon body flecked with red spots; its face is a paper target (white
and blue concentric rings) under a little white nurse cap with a black cross; two drooping teal wings; spindly
ochre legs ending in splayed toes, and thin grey arms hanging in front. Every part is a closed solid (thin discs,
boxes, ellipsoids, sticks) so it reads as layered paper from the front and still has volume from the side.

Rig (deform bones, each part rigidly bound to one bone):

    Root ─┬─ Body ─┬─ Cap
          │        ├─ Wing.L / Wing.R   (flap about the forward axis)
          │        └─ Arm.L / Arm.R     (swing fore/aft)
          └─ Leg.L / Leg.R              (swing fore/aft)

Clips (30 fps, looping; the last key repeats the first):

    Mx_Idle  1.6 s  : slow hover bob, a lazy sway, wings buzzing gently, the cap nodding
    Mx_Walk  0.53 s : a scurrying waddle in place (the engine moves the enemy): legs scissor, body bobs twice and
                      rolls side to side leaning forward, wings beat fast, arms swing against the legs

Size: ~1.6 m tall and ~0.9 m wide, the Grunt hit capsule (Common/Game/EnemyArchetype.h: radius 0.45, height 1.6).

Run headless (no open scene is touched):
    blender -b --factory-startup --python Tools/Soulgem/Assets/monster1/author_monster1.py -- \
        --out Tools/Soulgem/Assets/monster1/source/Monster1.blend [--variant 1|2] [--preview <png>]

Conventions (cooked with --pivot feet --forward=-Y): Blender +Z = up (engine +Y), -Y = forward (engine +Z), so the
character's left is +X. Materials are Principled BSDF (lit); colors are sRGB hex converted to linear.
"""

import math
import random
import sys

import bmesh
import bpy
from mathutils import Matrix, Quaternion, Vector

SEED = 7
TAU = 2.0 * math.pi
FPS = 30
IDLE_FRAMES = 48   # 1.6 s
WALK_FRAMES = 16   # 0.53 s

# Body: an ellipsoid, flattened front to back like a thick paper disc.
BODY_CENTRE = Vector((0.0, 0.0, 0.95))
BODY_RADII = Vector((0.5, 0.3, 0.52))
# Face: concentric discs stacked toward the viewer (-Y), outermost first.
FACE_RINGS = (0.37, 0.31, 0.25, 0.19, 0.13, 0.075)
FACE_LAYER = 0.012


def srgb(hex_color):
    def channel(c):
        c /= 255.0
        return c / 12.92 if c <= 0.04045 else ((c + 0.055) / 1.055) ** 2.4
    return (channel((hex_color >> 16) & 0xFF), channel((hex_color >> 8) & 0xFF), channel(hex_color & 0xFF), 1.0)


# Material roles -> Monster1 colors. A variant overrides some roles; material names are "<prefix>_<role>".
BASE_PALETTE = {
    "Body": srgb(0x3A1A1C),     # dark maroon body (the "tambourine")
    "Spot": srgb(0xC23A2E),     # red spots
    "Outline": srgb(0x1A1214),  # paper outline behind the face, cap and wings
    "White": srgb(0xF2F0EA),    # face rings, cap
    "Ring": srgb(0x2D3F9E),     # coloured face rings (blue)
    "Cross": srgb(0x151515),    # cap cross
    "Wing": srgb(0x7EBFB8),     # teal wings
    "Vein": srgb(0x3E7F7C),     # wing vein
    "Leg": srgb(0xC99A3A),      # ochre legs
    "Arm": srgb(0x9EA3A8),      # grey arms
}
MATERIAL_ORDER = list(BASE_PALETTE)

VARIANTS = {
    1: {"name": "Monster1", "prefix": "M1", "colors": {}},
    2: {"name": "Monster2", "prefix": "M2", "colors": {
        "Body": srgb(0x3B8C3E),  # green tambourine body
        "Ring": srgb(0xF2C618),  # yellow target rings
    }},
}
VARIANT = VARIANTS[1]  # set by main()


def clip_name(kind):
    return f"{VARIANT['prefix']}_{kind}"

# Bones: name -> (head, tail, parent). Arm/Leg/Wing ".L" are mirrored to ".R" (x -> -x).
BONES = {
    "Root": ((0.0, 0.0, 0.0), (0.0, 0.0, 0.3), None),
    "Body": ((0.0, 0.0, 0.62), (0.0, 0.0, 1.3), "Root"),
    "Cap": ((0.0, -0.1, 1.36), (0.0, -0.1, 1.62), "Body"),
    "Wing.L": ((0.42, 0.05, 1.08), (0.95, 0.05, 0.72), "Body"),
    "Arm.L": ((0.3, -0.2, 0.62), (0.32, -0.3, 0.2), "Body"),
    "Leg.L": ((0.15, 0.0, 0.48), (0.18, -0.02, 0.04), "Root"),
}


def mirrored(name):
    return name[:-2] + ".R" if name.endswith(".L") else None


def mirror_point(p):
    return (-p[0], p[1], p[2])


# ----- Geometry ---------------------------------------------------------------------------------------------------
class Builder:
    """One bmesh; every primitive records its material and the bone it is rigidly bound to."""

    def __init__(self):
        self.bm = bmesh.new()
        self.bone_layer = self.bm.verts.layers.int.new("bone")
        self.bone_names = []

    def _bone_index(self, bone):
        if bone not in self.bone_names:
            self.bone_names.append(bone)
        return self.bone_names.index(bone)

    def _tag(self, verts, material, bone, smooth):
        index = self._bone_index(bone)
        for v in verts:
            v[self.bone_layer] = index
        mat = MATERIAL_ORDER.index(material)
        for face in {f for v in verts for f in v.link_faces}:
            face.material_index = mat
            face.smooth = smooth

    def ellipsoid(self, centre, radii, material, bone, rotation=Matrix.Identity(3), segments=(20, 12), smooth=True):
        geom = bmesh.ops.create_uvsphere(self.bm, u_segments=segments[0], v_segments=segments[1], radius=1.0)
        xf = Matrix.Translation(centre) @ rotation.to_4x4() @ Matrix.Diagonal((*radii, 1.0))
        bmesh.ops.transform(self.bm, matrix=xf, verts=geom["verts"])
        self._tag(geom["verts"], material, bone, smooth)

    def stick(self, a, b, radius, material, bone, tip_radius=None, segments=7):
        """A closed cylinder (or cone) from a to b."""
        a, b = Vector(a), Vector(b)
        axis = b - a
        geom = bmesh.ops.create_cone(self.bm, cap_ends=True, cap_tris=False, segments=segments,
                                     radius1=radius, radius2=tip_radius if tip_radius is not None else radius,
                                     depth=axis.length)
        rot = Vector((0, 0, 1)).rotation_difference(axis.normalized()).to_matrix().to_4x4()
        bmesh.ops.transform(self.bm, matrix=Matrix.Translation((a + b) * 0.5) @ rot, verts=geom["verts"])
        self._tag(geom["verts"], material, bone, smooth=False)

    def disc(self, centre, radius, y_from, y_to, material, bone, segments=40):
        """A flat disc facing -Y (the viewer), spanning y_from..y_to."""
        self.stick((centre[0], y_from, centre[2]), (centre[0], y_to, centre[2]), radius, material, bone,
                   segments=segments)

    def box(self, centre, size, material, bone, frame=Matrix.Identity(4), taper_top=1.0):
        geom = bmesh.ops.create_cube(self.bm, size=1.0)
        for v in geom["verts"]:
            if v.co.z > 0.0:
                v.co.x *= taper_top
        xf = frame @ Matrix.Translation(centre) @ Matrix.Diagonal((*size, 1.0))
        bmesh.ops.transform(self.bm, matrix=xf, verts=geom["verts"])
        self._tag(geom["verts"], material, bone, smooth=False)


def build_body(b):
    b.ellipsoid(BODY_CENTRE, BODY_RADII, "Body", "Body", segments=(32, 18))
    # Red spots on the rim around the face and on the back, half sunk into the body.
    rng = random.Random(SEED)
    for ring, (beta, count, size) in enumerate(((math.radians(68), 11, 0.075), (math.radians(128), 7, 0.085))):
        for i in range(count):
            theta = TAU * (i + 0.5 * ring + rng.uniform(-0.18, 0.18)) / count
            u = Vector((math.cos(theta) * math.sin(beta), -math.cos(beta), math.sin(theta) * math.sin(beta)))
            p = BODY_CENTRE + Vector((u.x * BODY_RADII.x, u.y * BODY_RADII.y, u.z * BODY_RADII.z))
            s = size * rng.uniform(0.8, 1.2)
            b.ellipsoid(p, (s, s * 0.7, s), "Spot", "Body", segments=(10, 6))


def build_face(b):
    # Dark paper rim reaching back into the body, then the target rings stacked toward the viewer.
    front = -BODY_RADII.y
    b.disc(BODY_CENTRE, FACE_RINGS[0] + 0.03, -0.12, front - 0.015, "Outline", "Body")
    y = front - 0.015
    for i, radius in enumerate(FACE_RINGS):
        b.disc(BODY_CENTRE, radius, y, y - FACE_LAYER, "White" if i % 2 == 0 else "Ring", "Body")
        y -= FACE_LAYER


def build_cap(b):
    # A tapered white cap leaning back on the crown, a dark outline behind it, and the black cross in front.
    frame = Matrix.Translation((0.0, -0.1, 1.47)) @ Matrix.Rotation(math.radians(12), 4, "X")
    b.box((0.0, 0.02, -0.005), (0.64, 0.05, 0.27), "Outline", "Cap", frame, taper_top=1.1)
    b.box((0.0, 0.0, 0.0), (0.58, 0.07, 0.23), "White", "Cap", frame, taper_top=1.12)
    b.box((0.0, -0.045, 0.0), (0.05, 0.03, 0.17), "Cross", "Cap", frame)
    b.box((0.0, -0.045, 0.01), (0.16, 0.03, 0.05), "Cross", "Cap", frame)


def build_wing(b, side):
    s = 1.0 if side == "L" else -1.0
    pivot = Vector((0.42 * s, 0.05, 1.08))
    droop = math.radians(35)
    rot = Matrix.Rotation(droop if s > 0 else math.pi - droop, 3, "Y")
    direction = rot @ Vector((1.0, 0.0, 0.0))
    centre = pivot + direction * 0.36
    bone = f"Wing.{side}"
    b.ellipsoid(centre, (0.38, 0.025, 0.215), "Outline", bone, rot)
    b.ellipsoid(centre + Vector((0, -0.004, 0)), (0.36, 0.035, 0.2), "Wing", bone, rot)
    b.ellipsoid(centre + direction * 0.03 + Vector((0, -0.006, 0)), (0.25, 0.04, 0.05), "Vein", bone, rot,
                segments=(14, 8))


def build_leg(b, side):
    s = 1.0 if side == "L" else -1.0
    bone = f"Leg.{side}"
    hip, knee, ankle = Vector((0.15 * s, 0.0, 0.5)), Vector((0.21 * s, -0.03, 0.24)), Vector((0.18 * s, -0.02, 0.05))
    b.stick(hip, knee, 0.032, "Leg", bone)
    b.stick(knee, ankle, 0.028, "Leg", bone)
    b.stick(knee, knee + Vector((0.09 * s, 0.02, -0.07)), 0.018, "Leg", bone, tip_radius=0.006)  # root-like twig
    for toe in (Vector((0.1 * s, -0.12, -0.04)), Vector((-0.04 * s, -0.13, -0.04)), Vector((0.02 * s, 0.1, -0.04))):
        b.stick(ankle, ankle + toe, 0.02, "Leg", bone, tip_radius=0.008)


def build_arm(b, side):
    s = 1.0 if side == "L" else -1.0
    bone = f"Arm.{side}"
    shoulder, elbow, wrist = Vector((0.3 * s, -0.2, 0.62)), Vector((0.36 * s, -0.3, 0.4)), Vector((0.31 * s, -0.33, 0.22))
    b.stick(shoulder, elbow, 0.022, "Arm", bone)
    b.stick(elbow, wrist, 0.02, "Arm", bone)
    b.ellipsoid(wrist + Vector((0, -0.01, -0.03)), (0.045, 0.03, 0.055), "Arm", bone, segments=(10, 6))


def material(name, color):
    mat = bpy.data.materials.get(name) or bpy.data.materials.new(name)
    mat.use_nodes = True
    bsdf = next(n for n in mat.node_tree.nodes if n.type == "BSDF_PRINCIPLED")
    sockets = {s.identifier: s for s in bsdf.inputs}
    sockets["Base Color"].default_value = color
    if "Roughness" in sockets:
        sockets["Roughness"].default_value = 0.85  # matte paper
    mat.diffuse_color = color
    return mat


def build_mesh():
    b = Builder()
    build_body(b)
    build_face(b)
    build_cap(b)
    for side in ("L", "R"):
        build_wing(b, side)
        build_leg(b, side)
        build_arm(b, side)
    bm = b.bm
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
    bmesh.ops.triangulate(bm, faces=bm.faces)
    bone_of_vertex = [b.bone_names[v[b.bone_layer]] for v in bm.verts]
    mesh = bpy.data.meshes.new(VARIANT["name"])
    bm.to_mesh(mesh)
    bm.free()
    palette = {**BASE_PALETTE, **VARIANT["colors"]}
    for role in MATERIAL_ORDER:
        mesh.materials.append(material(f"{VARIANT['prefix']}_{role}", palette[role]))
    obj = bpy.data.objects.new(VARIANT["name"], mesh)
    bpy.context.scene.collection.objects.link(obj)
    groups = {name: obj.vertex_groups.new(name=name) for name in sorted(set(bone_of_vertex))}
    for index, name in enumerate(bone_of_vertex):
        groups[name].add([index], 1.0, "REPLACE")
    return obj


# ----- Rig ----------------------------------------------------------------------------------------------------------
def build_armature():
    data = bpy.data.armatures.new(VARIANT["name"] + "Rig")
    arm = bpy.data.objects.new(VARIANT["name"] + "Rig", data)
    bpy.context.scene.collection.objects.link(arm)
    bpy.context.view_layer.objects.active = arm
    bpy.ops.object.mode_set(mode="EDIT")
    specs = {}
    for name, (head, tail, parent) in BONES.items():
        specs[name] = (head, tail, parent)
        twin = mirrored(name)
        if twin is not None:
            specs[twin] = (mirror_point(head), mirror_point(tail), parent)
    for name, (head, tail, parent) in specs.items():
        bone = data.edit_bones.new(name)
        bone.head, bone.tail = head, tail
        bone.roll = 0.0
        bone.use_deform = True
    for name, (_, _, parent) in specs.items():
        if parent is not None:
            data.edit_bones[name].parent = data.edit_bones[parent]
    bpy.ops.object.mode_set(mode="OBJECT")
    for pb in arm.pose.bones:
        pb.rotation_mode = "QUATERNION"
    return arm


def bind(mesh_obj, arm):
    mesh_obj.parent = arm
    modifier = mesh_obj.modifiers.new("Armature", "ARMATURE")
    modifier.object = arm


# ----- Clips --------------------------------------------------------------------------------------------------------
def pose_bone(arm, name, world_rotation=None, world_offset=None):
    """Sets a bone's pose as a rotation about its head and an offset, both given in armature (world) axes."""
    pb = arm.pose.bones[name]
    rest = pb.bone.matrix_local.to_quaternion()
    if world_rotation is not None:
        pb.rotation_quaternion = rest.inverted() @ world_rotation @ rest
    if world_offset is not None:
        pb.location = rest.inverted() @ Vector(world_offset)


def axis_angle(axis, degrees):
    return Quaternion(Vector(axis), math.radians(degrees))


def idle_pose(arm, p):
    bob = math.sin(TAU * p)
    sway = math.sin(TAU * p + 0.5)
    flap = 8.0 + 10.0 * math.sin(TAU * 2.0 * p)
    pose_bone(arm, "Body", axis_angle((0, 1, 0), 3.0 * sway), (0.0, 0.0, 0.035 * bob))
    pose_bone(arm, "Cap", axis_angle((1, 0, 0), 4.0 * math.sin(TAU * 2.0 * p + 1.0)))
    pose_bone(arm, "Wing.L", axis_angle((0, 1, 0), -flap))  # negative about +Y lifts the +X wing
    pose_bone(arm, "Wing.R", axis_angle((0, 1, 0), flap))
    pose_bone(arm, "Arm.L", axis_angle((1, 0, 0), 5.0 * math.sin(TAU * p)))
    pose_bone(arm, "Arm.R", axis_angle((1, 0, 0), 5.0 * math.sin(TAU * p + 0.8)))
    pose_bone(arm, "Leg.L", axis_angle((1, 0, 0), 3.0 * math.sin(TAU * p)))
    pose_bone(arm, "Leg.R", axis_angle((1, 0, 0), -3.0 * math.sin(TAU * p)))


def walk_pose(arm, p):
    stride = math.sin(TAU * p)
    bob = 0.5 * (1.0 - math.cos(TAU * 2.0 * p))  # two bobs per cycle, one per step
    flap = 15.0 + 30.0 * math.sin(TAU * 3.0 * p)
    lean = axis_angle((1, 0, 0), 9.0)              # positive about +X tips the top toward -Y (forward)
    roll = axis_angle((0, 1, 0), 7.0 * stride)
    pose_bone(arm, "Body", lean @ roll, (0.0, 0.0, 0.06 * bob))
    pose_bone(arm, "Cap", axis_angle((1, 0, 0), 6.0 * math.sin(TAU * 2.0 * p + 0.6)))
    pose_bone(arm, "Wing.L", axis_angle((0, 1, 0), -flap))
    pose_bone(arm, "Wing.R", axis_angle((0, 1, 0), flap))
    pose_bone(arm, "Leg.L", axis_angle((1, 0, 0), -35.0 * stride))  # negative about +X swings the foot forward
    pose_bone(arm, "Leg.R", axis_angle((1, 0, 0), 35.0 * stride))
    pose_bone(arm, "Arm.L", axis_angle((1, 0, 0), 25.0 * stride))   # arms against the legs
    pose_bone(arm, "Arm.R", axis_angle((1, 0, 0), -25.0 * stride))


def reset_pose(arm):
    for pb in arm.pose.bones:
        pb.location = (0.0, 0.0, 0.0)
        pb.rotation_quaternion = (1.0, 0.0, 0.0, 0.0)


def make_action(arm, name, frames, pose_fn):
    old = bpy.data.actions.get(name)
    if old is not None:
        bpy.data.actions.remove(old)
    act = bpy.data.actions.new(name)
    act.use_fake_user = True
    arm.animation_data_create()
    arm.animation_data.action = act
    for f in range(frames + 1):  # the last key repeats frame 0, so the loop is seamless
        reset_pose(arm)
        pose_fn(arm, (f % frames) / frames)
        for pb in arm.pose.bones:
            pb.keyframe_insert("location", frame=f, group=pb.name)
            pb.keyframe_insert("rotation_quaternion", frame=f, group=pb.name)
    for layer in getattr(act, "layers", []):
        for strip in layer.strips:
            for bag in strip.channelbags:
                for fc in bag.fcurves:
                    for kp in fc.keyframe_points:
                        kp.interpolation = "LINEAR"  # keyed every frame already; the cook resamples at 30 fps
    return act


# ----- Preview ------------------------------------------------------------------------------------------------------
def render_preview(path, arm):
    scene = bpy.context.scene
    world = scene.world or bpy.data.worlds.new("World")
    scene.world = world
    world.use_nodes = True
    background = next(n for n in world.node_tree.nodes if n.type == "BACKGROUND")
    background.inputs["Color"].default_value = (0.55, 0.55, 0.52, 1.0)
    sun_data = bpy.data.lights.new("PreviewSun", "SUN")
    sun_data.energy = 3.0
    sun = bpy.data.objects.new("PreviewSun", sun_data)
    sun.rotation_euler = (math.radians(50), 0.0, math.radians(-30))
    scene.collection.objects.link(sun)
    cam_data = bpy.data.cameras.new("PreviewCam")
    cam = bpy.data.objects.new("PreviewCam", cam_data)
    scene.collection.objects.link(cam)
    cam.location = (1.6, -3.4, 1.4)
    cam.rotation_euler = (Vector((0.0, 0.0, 0.85)) - cam.location).to_track_quat("-Z", "Y").to_euler()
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
    scene.render.resolution_x = 560
    scene.render.resolution_y = 560
    # Two shots: the idle pose, and the walk at its widest stride.
    arm.animation_data.action = bpy.data.actions[clip_name("Idle")]
    scene.frame_set(0)
    scene.render.filepath = path
    bpy.ops.render.render(write_still=True)
    arm.animation_data.action = bpy.data.actions[clip_name("Walk")]
    scene.frame_set(WALK_FRAMES // 4)
    scene.render.filepath = path.replace(".png", "_walk.png")
    bpy.ops.render.render(write_still=True)
    for obj, data, store in ((cam, cam_data, bpy.data.cameras), (sun, sun_data, bpy.data.lights)):
        bpy.data.objects.remove(obj)
        store.remove(data)


def main(argv):
    args = argv[argv.index("--") + 1:] if "--" in argv else []
    out = args[args.index("--out") + 1] if "--out" in args else None
    preview = args[args.index("--preview") + 1] if "--preview" in args else None
    global VARIANT
    VARIANT = VARIANTS[int(args[args.index("--variant") + 1]) if "--variant" in args else 1]

    if out is not None:  # headless: start from an empty scene
        for obj in list(bpy.data.objects):
            bpy.data.objects.remove(obj)
    scene = bpy.context.scene
    scene.render.fps = FPS
    scene.render.fps_base = 1.0

    mesh_obj = build_mesh()
    arm = build_armature()
    bind(mesh_obj, arm)
    make_action(arm, clip_name("Walk"), WALK_FRAMES, walk_pose)
    make_action(arm, clip_name("Idle"), IDLE_FRAMES, idle_pose)  # left assigned: the file opens in the idle pose
    scene.frame_start, scene.frame_end = 0, IDLE_FRAMES
    dims = tuple(round(d, 3) for d in mesh_obj.dimensions)
    print(f"built {mesh_obj.name}: {len(mesh_obj.data.vertices)} verts, {len(mesh_obj.data.polygons)} tris, "
          f"dims {dims}, bones {[b.name for b in arm.data.bones]}")
    if preview is not None:
        render_preview(preview, arm)
        arm.animation_data.action = bpy.data.actions[clip_name("Idle")]
        scene.frame_set(0)
    if out is not None:
        bpy.ops.wm.save_as_mainfile(filepath=out)
        print(f"saved {out}")


main(sys.argv)
