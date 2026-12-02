"""Procedurally authors Madoka's locomotion clips (M_Idle, M_Walk) on the rig's IK controls.

The .blend shipped with actions (Idle/Walk/Run/...) that key control bones from another version of the rig
(BrazoControl_L, Cabeza, ...), so they bake to a static pose. This script replaces them with clips that key the
bones this armature actually has: IK.Body, IK.Foot.*, IK.Hand.*, IK.Elbow.*, Pelvis, SpineB, Head, Coleta_*.
The cooker samples the evaluated pose (IK and constraints applied), so keying only the controls is enough.

Run inside Blender with Madoka.blend open (Scripting tab, or the MCP), then save the .blend:
    exec(open(r"<repo>/Tools/Soulgem/Assets/Player/kaname-madoka/author_locomotion.py").read())

Conventions (Blender space): forward = -Y, up = +Z, the character's left side = +X. Model units (~6.8 tall);
the cook scales by 0.26 to meters. Walk is authored in place: gameplay moves the character.
"""

import math

import bpy
from mathutils import Euler, Quaternion, Vector

TAU = 2.0 * math.pi

# Walk tuning. The stance foot slides back 2*STRIDE_HALF per half cycle; keep the client's walk speed in sync:
#   speed_m_per_s = 2 * STRIDE_HALF * COOK_SCALE / (WALK_FRAMES / 2 / fps)
STRIDE_HALF = 1.05  # foot travel either side of the hip, model units
FOOT_LIFT = 0.45
WALK_FRAMES = 20
IDLE_FRAMES = 72

# Run tuning, derived from the gameplay speed (game::MovementTuning::kMoveSpeed in Common/Game/SimConfig.h).
# The planted ankle travels RUN_CONTACT units during RUN_DUTY of the cycle, so its speed equals the ground speed:
#   RUN_CONTACT / (RUN_DUTY * RUN_FRAMES / fps) * COOK_SCALE == RUN_SPEED
COOK_SCALE = 0.26   # --scale passed to the cook in Client/CMakeLists.txt
RUN_SPEED = 6.0     # m/s
RUN_FRAMES = 12     # one stride (two steps) in scene frames; ~0.5 s at 24 fps -> 240 steps/min
RUN_CONTACT = 3.2   # ankle travel during stance, model units (~0.83 m)
RUN_TOUCHDOWN_Y = -0.95  # where the foot lands relative to the hip (forward = -Y)
RUN_LIFT = 1.1


def _scene_fps():
    r = bpy.context.scene.render
    return r.fps / r.fps_base


RUN_DUTY = RUN_CONTACT * COOK_SCALE / RUN_SPEED / (RUN_FRAMES / _scene_fps())  # stance fraction of the cycle

KEYED = ["IK.Body", "Pelvis", "SpineB", "Neck", "Head", "IK.Foot.L", "IK.Foot.R", "IK.Hand.L", "IK.Hand.R",
         "IK.Elbow.L", "IK.Elbow.R", "Coleta_L", "Coleta_R"]

arm = bpy.data.objects["Armature"]
B = arm.data.bones
P = arm.pose.bones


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


def hand(side, offset=(0.0, 0.0, 0.0), extra=None):
    """Arms down from the bind T-pose: hand beside the skirt, elbow pole behind the elbow."""
    s = 1.0 if side == "L" else -1.0
    rest = B[f"IK.Hand.{side}"].head_local
    target = Vector((0.92 * s, -0.05, 3.55)) + Vector(offset)
    rest_dir = (B[f"IK.Hand.{side}"].tail_local - rest).normalized()
    q = rest_dir.rotation_difference(Vector((0.12 * s, -0.12, -1.0)).normalized())
    if extra is not None:
        q = extra @ q
    set_bone(f"IK.Hand.{side}", target - rest, q)
    set_bone(f"IK.Elbow.{side}", Vector((0.9 * s, 1.0, 4.3)) - B[f"IK.Elbow.{side}"].head_local)


def make_action(name, frames, pose_fn):
    old = bpy.data.actions.get(name)
    if old is not None:
        bpy.data.actions.remove(old)
    act = bpy.data.actions.new(name)
    act.use_fake_user = True
    arm.animation_data_create()
    arm.animation_data.action = act
    for f in range(frames + 1):  # the last key repeats frame 0, so the loop is seamless
        reset()
        pose_fn((f % frames) / frames)
        for n in KEYED:
            P[n].keyframe_insert("location", frame=f, group=n)
            P[n].keyframe_insert("rotation_quaternion", frame=f, group=n)
    for layer in act.layers:
        for strip in layer.strips:
            for bag in strip.channelbags:
                for fc in bag.fcurves:
                    for kp in fc.keyframe_points:
                        kp.interpolation = "LINEAR"  # keyed every frame already; the cook resamples at 30 fps
    return act


def idle(p):
    breath = math.sin(TAU * p)
    sway = math.sin(TAU * p + 0.6)
    set_bone("IK.Body", (0.03 * sway, 0.0, -0.08 + 0.025 * breath))
    set_bone("Pelvis", rot_arm=eul(y=1.2 * sway))
    set_bone("SpineB", rot_arm=eul(x=-1.5 * breath, y=-1.0 * sway))
    set_bone("Head", rot_arm=eul(x=1.0 * breath, y=2.0 * math.sin(TAU * p + 1.5)))
    hand("L", (0.0, 0.02 * breath, 0.03 * breath))
    hand("R", (0.0, 0.02 * breath, 0.03 * breath))
    set_bone("Coleta_L", rot_arm=eul(y=1.5 * breath))
    set_bone("Coleta_R", rot_arm=eul(y=-1.5 * breath))


def foot(side, p):
    """p=0 heel strike in front; stance to 0.5 (constant-speed slide back); swing 0.5..1."""
    a = STRIDE_HALF
    if p < 0.5:
        t = p / 0.5
        y = -a + 2.0 * a * t
        z = 0.0
        pitch = -12.0 * (1.0 - t) ** 3 + 14.0 * max(0.0, (t - 0.75) / 0.25) ** 2  # toe up -> heel lifting
    else:
        t = (p - 0.5) / 0.5
        ease = 0.5 - 0.5 * math.cos(math.pi * t)
        y = a - 2.0 * a * ease
        z = FOOT_LIFT * math.sin(math.pi * t) ** 1.5
        pitch = 14.0 * (1.0 - t) ** 2 + 20.0 * math.sin(math.pi * t) * (1.0 - t) - 12.0 * t ** 3
    if pitch > 0.0:
        z += 0.04 * pitch / 14.0  # raise the ankle a little so the toe does not dig into the ground
    set_bone(f"IK.Foot.{side}", (0.0, y, z), rot_arm=eul(x=pitch))


def walk(p):
    foot("L", p)
    foot("R", (p + 0.5) % 1.0)
    swing = math.cos(TAU * p)          # +1 at p=0: left foot in front
    bob = math.cos(TAU * 2.0 * p)      # +1 at both contacts (lowest), -1 at both passing poses (highest)
    set_bone("IK.Body", (0.07 * math.cos(TAU * p + 0.4), -0.05, -0.11 - 0.075 * bob), rot_arm=eul(x=3.0))
    set_bone("Pelvis", rot_arm=eul(z=-7.0 * swing, y=3.0 * swing))
    set_bone("SpineB", rot_arm=eul(z=9.0 * swing, x=4.0))
    set_bone("Head", rot_arm=eul(z=-3.0 * swing, x=-3.0))
    hand("L", (0.0, 0.42 * swing, 0.05 * max(0.0, -swing)), extra=eul(x=-12.0 * swing))
    hand("R", (0.0, -0.42 * swing, 0.05 * max(0.0, swing)), extra=eul(x=12.0 * swing))
    flick = math.sin(TAU * 2.0 * p)
    set_bone("Coleta_L", rot_arm=eul(y=4.0 * flick, x=-4.0))
    set_bone("Coleta_R", rot_arm=eul(y=-4.0 * flick, x=-4.0))


def run(p):
    """Run cycle matched to RUN_SPEED: short stance (duty RUN_DUTY), flight phase, heel kick, bent arms."""
    for side, phase in (("L", p), ("R", (p + 0.5) % 1.0)):
        if phase < RUN_DUTY:  # stance: the ankle slides back at exactly the ground speed
            t = phase / RUN_DUTY
            y = RUN_TOUCHDOWN_Y + RUN_CONTACT * t
            z = 0.45 * max(0.0, (t - 0.55) / 0.45) ** 2  # heel peels off toward toe-off
            pitch = -8.0 * (1.0 - t) ** 2 + 38.0 * max(0.0, (t - 0.5) / 0.5) ** 2
        else:                 # swing: heel kicks up behind, knee drives the foot forward
            t = (phase - RUN_DUTY) / (1.0 - RUN_DUTY)
            ease = 0.5 - 0.5 * math.cos(math.pi * t)
            y = (RUN_TOUCHDOWN_Y + RUN_CONTACT) - (RUN_CONTACT + 0.0) * ease
            z = 0.45 * (1.0 - t) ** 2 + RUN_LIFT * math.sin(math.pi * t ** 0.75) ** 1.2
            pitch = 38.0 * (1.0 - t) ** 1.5 + 10.0 * math.sin(math.pi * t) - 8.0 * t ** 3
        set_bone(f"IK.Foot.{side}", (0.0, y, z), rot_arm=eul(x=pitch))

    swing = math.cos(TAU * (p - RUN_DUTY / 2.0))       # +1 at left mid-stance
    bob = math.cos(TAU * 2.0 * (p - RUN_DUTY / 2.0))   # +1 at each mid-stance (lowest), -1 mid-flight (highest)
    set_bone("IK.Body", (0.04 * swing, 0.18, -0.29 - 0.08 * bob), rot_arm=eul(x=5.0))
    set_bone("Pelvis", rot_arm=eul(z=-9.0 * swing))
    set_bone("SpineB", rot_arm=eul(z=12.0 * swing, x=8.0))
    set_bone("Head", rot_arm=eul(z=-5.0 * swing, x=-9.0))
    for side, s in (("L", 1.0), ("R", -1.0)):
        fwd = swing * s  # left hand forward while the left foot is planted (the right leg swings through)
        rest = B[f"IK.Hand.{side}"].head_local
        target = Vector((0.62 * s - 0.12 * s * max(0.0, fwd), -0.15 - 0.55 * fwd, 4.05 + 0.22 * max(0.0, fwd)))
        q = (B[f"IK.Hand.{side}"].tail_local - rest).normalized().rotation_difference(
            Vector((0.15 * s, -1.0, -0.35)).normalized())
        set_bone(f"IK.Hand.{side}", target - rest, q)
        set_bone(f"IK.Elbow.{side}", Vector((1.0 * s, 1.3, 4.1)) - B[f"IK.Elbow.{side}"].head_local)
    set_bone("Coleta_L", rot_arm=eul(y=8.0 * bob, x=-10.0))
    set_bone("Coleta_R", rot_arm=eul(y=-8.0 * bob, x=-10.0))


make_action("M_Idle", IDLE_FRAMES, idle)
make_action("M_Walk", WALK_FRAMES, walk)
make_action("M_Run", RUN_FRAMES, run)
reset()
arm.animation_data.action = bpy.data.actions["M_Idle"]
arm.animation_data.action_slot = bpy.data.actions["M_Idle"].slots[0]
print(f"authored M_Idle {IDLE_FRAMES}f, M_Walk {WALK_FRAMES}f, M_Run {RUN_FRAMES}f (duty {RUN_DUTY:.3f})")
