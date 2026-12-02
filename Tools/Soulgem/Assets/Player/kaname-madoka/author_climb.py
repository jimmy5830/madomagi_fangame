"""Procedurally authors Madoka's stair climb (M_StairClimb) for the dungeon's exit stair (Upstair.blend).

The clip is matched to the stair, not generic: Tools/Soulgem/Assets/dungeon/author_upstair.py builds steps of
RISE x RUN metres, and one half cycle of this clip climbs exactly one of them. Like the walk it is authored in place:
the game moves Madoka up the flight (client MapTransitionCutscene) at the speed this clip was made for, so her planted
foot stays on its step.

Run headless (it saves the .blend), or inside Blender with Madoka.blend open:
    blender -b --factory-startup Madoka.blend --python author_climb.py
    exec(open(r"<repo>/Tools/Soulgem/Assets/Player/kaname-madoka/author_climb.py").read())   # then save

Conventions as author_locomotion.py (Blender space): forward = -Y, up = +Z, her left = +X, model units (~6.8 tall),
cooked with --scale COOK_SCALE to metres. Only the rig's controls are keyed (IK.Body, IK.Foot.*, IK.Hand.*, ...).

Feet relative to the root (the engine's feet position) while climbing, with h = one step's rise in model units:
    front foot (stance start)  half a RUN ahead,  FRONT_RISE * h up    -> on the next step
    back foot  (stance end)    half a RUN behind, (FRONT_RISE - 1) * h -> on the step below
The game raises the root along the flight as y = RISE / RUN * z + ROOT_LIFT (metres, stair space; see
StairClimbTuning in Common/include/Common/Game/StairClimb.h), which is what puts both feet on step tops.
"""

import math
import sys

import bpy
from mathutils import Euler, Quaternion, Vector

TAU = 2.0 * math.pi

COOK_SCALE = 0.26          # --scale passed to the cook in Client/CMakeLists.txt
RISE = 0.3                 # m, author_upstair.py
RUN = 0.4                  # m, author_upstair.py
CLIMB_FRAMES = 22          # one cycle = two steps; ~0.92 s at 23.976 fps -> 0.87 m/s along the flight
FRONT_RISE = 0.8           # the front foot sits this fraction of a step above the root, the back one the rest below
FOOT_CLEARANCE = 0.55      # model units of extra lift mid-swing, so the toe clears the step nosing
BODY_DROP = 0.45           # hips lowered so the back leg still reaches its lower step

STEP_HALF = 0.5 * RUN / COOK_SCALE   # half a run, model units
STEP_RISE = RISE / COOK_SCALE        # one rise, model units

KEYED = ["IK.Body", "Pelvis", "SpineB", "Neck", "Head", "IK.Foot.L", "IK.Foot.R", "IK.Hand.L", "IK.Hand.R",
         "IK.Elbow.L", "IK.Elbow.R", "Coleta_L", "Coleta_R"]

arm = bpy.data.objects["Armature"]
B = arm.data.bones
P = arm.pose.bones


def scene_fps():
    r = bpy.context.scene.render
    return r.fps / r.fps_base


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
    """Arms down beside the skirt (as author_locomotion.hand), elbow pole behind the elbow."""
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
                        kp.interpolation = "LINEAR"
    return act


def foot(side, p):
    """p = 0: lands on the step ahead; stance to 0.5 (slides back and down one step, at the climb speed);
    swing 0.5..1: lifts from the step below over the nosing onto the step two above (relative: one up)."""
    front_z = FRONT_RISE * STEP_RISE
    back_z = front_z - STEP_RISE
    if p < 0.5:
        t = p / 0.5
        y = -STEP_HALF + 2.0 * STEP_HALF * t
        z = front_z - STEP_RISE * t
        pitch = 6.0 * max(0.0, (t - 0.7) / 0.3) ** 2  # flat on the tread, the heel peels off at the end
    else:
        t = (p - 0.5) / 0.5
        ease = 0.5 - 0.5 * math.cos(math.pi * t)
        y = STEP_HALF - 2.0 * STEP_HALF * ease
        # Up early (knee drives), then forward over the nosing, then down onto the tread.
        rise = math.sin(0.5 * math.pi * min(1.0, t / 0.6))
        z = back_z + STEP_RISE * rise + FOOT_CLEARANCE * math.sin(math.pi * t) ** 1.2
        pitch = 6.0 * (1.0 - t) ** 2 - 10.0 * math.sin(math.pi * t)  # toe up while it swings
    set_bone(f"IK.Foot.{side}", (0.0, y, z), rot_arm=eul(x=pitch))


def climb(p):
    foot("L", p)
    foot("R", (p + 0.5) % 1.0)
    swing = math.cos(TAU * p)          # +1 at p = 0: left foot ahead
    push = math.cos(TAU * 2.0 * p)     # +1 as a foot lands (lowest), -1 mid-step (pushed up)
    set_bone("IK.Body", (0.06 * math.cos(TAU * p + 0.4), -0.12, -BODY_DROP - 0.07 * push), rot_arm=eul(x=7.0))
    set_bone("Pelvis", rot_arm=eul(z=-6.0 * swing, y=3.0 * swing))
    set_bone("SpineB", rot_arm=eul(z=7.0 * swing, x=9.0))
    set_bone("Head", rot_arm=eul(z=-2.0 * swing, x=-8.0))  # eyes up the flight
    hand("L", (0.0, 0.30 * swing, 0.10 + 0.05 * max(0.0, -swing)), extra=eul(x=-10.0 * swing))
    hand("R", (0.0, -0.30 * swing, 0.10 + 0.05 * max(0.0, swing)), extra=eul(x=10.0 * swing))
    flick = math.sin(TAU * 2.0 * p)
    set_bone("Coleta_L", rot_arm=eul(y=3.0 * flick, x=-5.0))
    set_bone("Coleta_R", rot_arm=eul(y=-3.0 * flick, x=-5.0))


current = arm.animation_data.action if arm.animation_data else None
make_action("M_StairClimb", CLIMB_FRAMES, climb)
reset()
if current is not None and current.name in bpy.data.actions:
    arm.animation_data.action = current
    arm.animation_data.action_slot = current.slots[0]

cycle = CLIMB_FRAMES / scene_fps()
print(f"[author_climb] M_StairClimb {CLIMB_FRAMES}f = {cycle:.4f} s per two steps: "
      f"{2.0 * RUN / cycle:.3f} m/s along, {2.0 * RISE / cycle:.3f} m/s up; root lift {RISE * (1.0 - FRONT_RISE):.3f} m")

if bpy.app.background:
    bpy.context.preferences.filepaths.save_version = 0
    bpy.ops.wm.save_mainfile()
    print("[author_climb] saved", bpy.data.filepath)
