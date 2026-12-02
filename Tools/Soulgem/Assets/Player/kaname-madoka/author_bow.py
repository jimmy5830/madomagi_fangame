"""Authors Madoka's Frost Archer clips (M_BowDraw, M_BowHold, M_BowRelease) and the bow socket bones.

docs/archer.md sections 4 and 5. Run inside Blender with Madoka.blend open (Scripting tab, or the MCP), after
author_locomotion.py, then save the .blend:
    exec(open(r"<repo>/Tools/Soulgem/Assets/Player/kaname-madoka/author_bow.py").read())

What it does
  1. Socket bones (deform, no vertex weights, so the cook keeps them in the palette):
       Socket.Bow  child of Hand.L: the bow grip. Its axes ARE the bow's axes (Bow.blend): +Z up the limbs,
                   -Y the arrow's flight direction (bone Y points back along the forearm in the T pose).
       Socket.Nock child of Hand.R: where the drawing fingers hold the string.
  2. Upper-body clips. Only the bones of the engine's upper-body mask matter (SpineB + descendants, IK.Hand.*,
     IK.Elbow.*; MadokaBase::UpperBodyRoots); the legs are keyed at rest and masked out at runtime.
     The IK hand targets are solved iteratively so that the SOCKETS land on the aim line: the grip in front of
     the left shoulder, the nock straight behind it under the chin. The arrow and the string drawn by the client
     run between the two sockets, so a straight, level arrow line here means a straight shot in game.

Timing (keep in sync with client::gameplay::FrostArcher):
  M_BowDraw    0.4 s one-shot   frame 0 = bow raised, string hand on the string; ends at the anchor
  M_BowHold    2.0 s loop       full draw with a slow breath
  M_BowRelease 0.2 s one-shot   frame 0 = the release (string leaves the fingers), then the follow-through
Keys are placed at 30 fps sample times (scene frames of 24/30), so the cook samples exactly the authored poses.

Conventions (Blender space): forward = -Y, up = +Z, the character's left side = +X, model units (cook scale 0.26).
"""

import math

import bpy
from mathutils import Euler, Quaternion, Vector

TAU = 2.0 * math.pi
COOK_FPS = 30.0  # soulgem::kSgmClipSampleRate

DRAW_SECONDS = 0.4
HOLD_SECONDS = 2.0
RELEASE_SECONDS = 0.2

# Aim line (model units, armature space). The arrow runs from the nock (under the chin) to the arrow rest on the
# bow, level and straight ahead (-Y).
AIM_X = 0.10
AIM_Z = 5.42
GRIP_Y = -2.00
ARROW_REST_UP = 0.04 / 0.26     # Bow.blend: the arrow rests 4 cm above the grip
BRACE = 0.17 / 0.26             # Bow.blend: string 17 cm behind the grip
FULL_DRAW_Y = -0.45             # nock at the anchor
SPINE_TWIST = -25.0             # degrees about Z: the bow shoulder turns toward the target

KEYED = ["IK.Body", "Pelvis", "SpineB", "Neck", "Head", "IK.Foot.L", "IK.Foot.R", "IK.Hand.L", "IK.Hand.R",
         "IK.Elbow.L", "IK.Elbow.R", "Coleta_L", "Coleta_R"]
SOCKETS = {"Socket.Bow": ("Hand.L", (2.36, -0.03, 4.08), (-1.0, 0.0, 0.0)),
           "Socket.Nock": ("Hand.R", (-2.42, -0.06, 4.06), (1.0, 0.0, 0.0))}

arm = bpy.data.objects["Armature"]
B = arm.data.bones
P = arm.pose.bones


def ensure_sockets():
    if all(name in B for name in SOCKETS):
        return
    view_layer = bpy.context.view_layer
    previous = view_layer.objects.active
    view_layer.objects.active = arm
    bpy.ops.object.mode_set(mode="EDIT")
    eb = arm.data.edit_bones
    for name, (parent, head, direction) in SOCKETS.items():
        bone = eb.get(name) or eb.new(name)
        bone.head = Vector(head)
        bone.tail = Vector(head) + Vector(direction).normalized() * 0.3
        bone.align_roll(Vector((0.0, 0.0, 1.0)))
        bone.parent = eb[parent]
        bone.use_connect = False
        bone.use_deform = True  # kept in the cooked palette; it has no vertex group, so it moves nothing
    bpy.ops.object.mode_set(mode="OBJECT")
    view_layer.objects.active = previous


def reset():
    for pb in P:
        pb.rotation_mode = "QUATERNION"
        pb.location = (0.0, 0.0, 0.0)
        pb.rotation_quaternion = (1.0, 0.0, 0.0, 0.0)
        pb.scale = (1.0, 1.0, 1.0)


def eul(x=0.0, y=0.0, z=0.0):
    return Euler((math.radians(x), math.radians(y), math.radians(z)), "XYZ").to_quaternion()


def set_bone(name, delta=(0.0, 0.0, 0.0), rot_arm=None):
    """Offset and rotation in armature rest space, converted into the bone's local pose channels."""
    rest = B[name].matrix_local.to_3x3()
    rq = rest.to_quaternion()
    pb = P[name]
    pb.location = rest.inverted() @ Vector(delta)
    pb.rotation_quaternion = (rq.inverted() @ rot_arm @ rq) if rot_arm is not None else Quaternion()


def socket_head(name):
    bpy.context.view_layer.update()
    return P[name].head.copy()  # armature space (the armature sits at the world origin)


def place(ik_name, socket, goal, rotation, iterations=8):
    """Moves the IK hand target until `socket` lands on `goal` (the IK chain and the hand offset are nonlinear)."""
    target = Vector(goal) - (socket_head(socket) - P[ik_name].head)  # first guess: keep the current offset
    for _ in range(iterations):
        set_bone(ik_name, target - B[ik_name].head_local, rotation)
        error = Vector(goal) - socket_head(socket)
        if error.length < 1e-3:
            break
        target += error
    return error.length


def smoothstep(t):
    t = max(0.0, min(1.0, t))
    return t * t * (3.0 - 2.0 * t)


# Hand orientations relative to the T pose (armature axes).
BOW_HAND = eul(z=-90.0)                 # forearm/hand pointing at the target; Socket.Bow +Z stays up
STRING_HAND = eul(z=160.0) @ eul(y=-15.0)  # fingers hook the string pointing forward-left, wrist by the cheek


def body(breath=0.0, twist=SPINE_TWIST):
    set_bone("IK.Body", (0.0, 0.0, -0.08 + 0.02 * breath))
    set_bone("SpineB", rot_arm=eul(z=twist, x=-1.0 * breath))
    set_bone("Neck", rot_arm=eul(z=-0.4 * twist))
    set_bone("Head", rot_arm=eul(z=-0.45 * twist, x=-4.0))  # face the target again, chin down to the anchor
    set_bone("Coleta_L", rot_arm=eul(y=1.5 * breath))
    set_bone("Coleta_R", rot_arm=eul(y=-1.5 * breath))


def grip_goal(lift=0.0, drop=0.0):
    return Vector((AIM_X, GRIP_Y, AIM_Z - ARROW_REST_UP + lift - drop))


def bow_arm(lift=0.0, drop=0.0):
    set_bone("IK.Elbow.L", Vector((1.5, -0.6, 4.5)) - B["IK.Elbow.L"].head_local)
    return place("IK.Hand.L", "Socket.Bow", grip_goal(lift, drop), BOW_HAND)


def string_arm(nock_y, side=0.0, rise=0.0, rotation=STRING_HAND):
    set_bone("IK.Elbow.R", Vector((-1.4, 1.2, 5.6 + rise)) - B["IK.Elbow.R"].head_local)
    goal = Vector((AIM_X + side, nock_y, AIM_Z + rise))
    return place("IK.Hand.R", "Socket.Nock", goal, rotation)


def draw_pose(p):
    """p 0 -> 1: string hand from the string at rest (brace) back to the anchor, string elbow rising."""
    body(twist=SPINE_TWIST * smoothstep(p / 0.5 + 0.4))
    bow_arm()
    pull = smoothstep(p) ** 1.2
    nock_y = (GRIP_Y + BRACE) + (FULL_DRAW_Y - (GRIP_Y + BRACE)) * pull
    return string_arm(nock_y)


def hold_pose(p):
    breath = math.sin(TAU * p)
    body(breath)
    bow_arm(lift=0.01 * breath)
    return string_arm(FULL_DRAW_Y + 0.01 * breath, rise=0.01 * breath)


def release_pose(p):
    """p 0 -> 1: the string hand flies back past the jaw and opens out; the bow arm stays, then dips."""
    body()
    e = 1.0 - (1.0 - p) ** 3  # fast out, slow settle
    bow_arm(drop=0.12 * e)
    rotation = STRING_HAND.slerp(eul(z=200.0) @ eul(y=-40.0), e)
    return string_arm(FULL_DRAW_Y + 0.35 * e, side=-0.45 * e, rise=0.05 * e, rotation=rotation)


def make_action(name, seconds, pose_fn, loop):
    old = bpy.data.actions.get(name)
    if old is not None:
        bpy.data.actions.remove(old)
    act = bpy.data.actions.new(name)
    act.use_fake_user = True
    arm.animation_data_create()
    arm.animation_data.action = act
    fps = bpy.context.scene.render.fps / bpy.context.scene.render.fps_base
    samples = round(seconds * COOK_FPS)
    worst = 0.0
    for k in range(samples + 1):  # loop: the last key repeats frame 0; one-shot: the last key is the end pose
        frame = k * fps / COOK_FPS
        reset()
        worst = max(worst, pose_fn((k % samples) / samples if loop else k / samples))
        for n in KEYED:
            P[n].keyframe_insert("location", frame=frame, group=n)
            P[n].keyframe_insert("rotation_quaternion", frame=frame, group=n)
    for layer in act.layers:
        for strip in layer.strips:
            for bag in strip.channelbags:
                for fc in bag.fcurves:
                    for kp in fc.keyframe_points:
                        kp.interpolation = "LINEAR"
    print(f"authored {name}: {samples} samples ({seconds} s), {'loop' if loop else 'one-shot'}, "
          f"worst socket error {worst:.4f}")
    return act


ensure_sockets()
make_action("M_BowDraw", DRAW_SECONDS, draw_pose, loop=False)
make_action("M_BowHold", HOLD_SECONDS, hold_pose, loop=True)
make_action("M_BowRelease", RELEASE_SECONDS, release_pose, loop=False)
reset()
arm.animation_data.action = bpy.data.actions["M_Idle"]
arm.animation_data.action_slot = bpy.data.actions["M_Idle"].slots[0]
