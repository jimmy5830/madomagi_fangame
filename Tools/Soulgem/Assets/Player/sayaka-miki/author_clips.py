"""Authors Sayaka's game clips (s_idle, s_walk, s_run, s_jump, s_attack) and her sabre socket in Sayaka.blend.

Runs after author_import.py, on the .blend it wrote (the imported S_* clips stay untouched as source material):
    blender -b --factory-startup Tools/Soulgem/Assets/Player/sayaka-miki/source/Sayaka.blend \
        --python Tools/Soulgem/Assets/Player/sayaka-miki/author_clips.py [-- --no-save]

Only the s_* clips are cooked (Client/CMakeLists.txt passes --actions). Each one is derived from an imported clip:

    s_idle   <- S_Idle      loop; the small end-to-start mismatch is spread over the clip, so it loops seamlessly
    s_walk   <- S_Walk      loop, retimed so the planted foot slides back at game::MovementTuning::kWalkSpeed
    s_run    <- S_Dash      loop, retimed the same way to kMoveSpeed (Left Shift)
    s_jump   <- S_PreJump, S_Jump, S_Fall   one-shot over the jump's airtime (2 * kJumpSpeed / kGravity): push-off,
                tuck while rising, legs reaching down for the landing from the apex on
    s_attack <- S_Attack01  one-shot, played ATTACK_RATE times as fast (SayakaBase / LightningSwordsman timings)

The imported clips are in place already (no horizontal root motion: the cook would strip it anyway), so retiming
is all the locomotion needs. Every derived clip keys location + rotation of every bone on every frame (linear), like
Madoka's author_locomotion.py; the cook resamples at 30 fps.

Socket.Sabre: a deform bone without vertex weights (kept in the cooked palette, moves nothing) under RightHand_016,
at the grip inside her right fist (the importer's Eff2_018 effector). Its axes ARE the sabre's axes (Sabre.blend:
origin = grip, blade +Z, cutting edge -Y), so the engine places the sabre with the socket's bind rotation like the
bow (BowRig). Held reversed: the hand bone's own axes turned GRIP_ROLL about its Y, so in s_idle the blade hangs
from her right fist down and out to her right (not across her legs), the edge facing back.
"""

import math
import sys

import bpy
from mathutils import Matrix, Quaternion, Vector

# Game tuning these clips are timed to (Common/include/Common/Game/SimConfig.h, MovementTuning).
WALK_SPEED = 1.31   # m/s, kWalkSpeed
RUN_SPEED = 6.0     # m/s, kMoveSpeed
JUMP_SPEED = 4.5    # m/s, kJumpSpeed
GRAVITY = 9.81      # m/s^2, kGravity
ATTACK_RATE = 1.25  # s_attack plays S_Attack01 this much faster (1.52 s -> ~1.22 s)

SOCKET = "Socket.Sabre"
SOCKET_PARENT = "RightHand_016"
SOCKET_AT = "Eff2_018"  # grip point: the importer's right-hand effector bone
GRIP_ROLL = -100.0      # degrees about the hand's Y: blade out of the far side of the fist, down and outward
FEET = ("LeftFoot_040", "RightFoot_043")
CONTACT_BAND = 0.025    # m above the lowest ankle height that still counts as planted

arm = next(o for o in bpy.data.objects if o.type == "ARMATURE")
scene = bpy.context.scene
FPS = scene.render.fps / scene.render.fps_base
P = arm.pose.bones


def log(message):
    print(f"[author_clips] {message}", flush=True)


# ----- socket -------------------------------------------------------------------------------------------------

def ensure_socket():
    bpy.context.view_layer.objects.active = arm
    bpy.ops.object.mode_set(mode="EDIT")
    eb = arm.data.edit_bones
    hand = eb[SOCKET_PARENT]
    bone = eb.get(SOCKET) or eb.new(SOCKET)
    bone.head = eb[SOCKET_AT].head.copy()
    bone.tail = bone.head + Vector((0.0, 0.0, 0.1))
    # The hand bone's axes (X right, Y up the bone, Z forward... in the T-pose: X=+X, Y=+Z, Z=-Y), turned
    # GRIP_ROLL about Y: the edge (-Y) keeps facing the same way, the blade (+Z) swings from the thumb side of the
    # fist (across her body in s_idle) round to the far side, so it hangs down and out away from her.
    frame = hand.matrix.to_3x3() @ Matrix.Rotation(math.radians(GRIP_ROLL), 3, "Y")
    m = frame.to_4x4()
    m.translation = bone.head
    bone.matrix = m
    bone.length = 0.1
    bone.parent = hand
    bone.use_connect = False
    bone.use_deform = True  # kept in the cooked palette; no vertex group, so it moves nothing
    bpy.ops.object.mode_set(mode="OBJECT")
    b = arm.data.bones[SOCKET]
    axes = b.matrix_local.to_3x3()
    log(f"{SOCKET} under {SOCKET_PARENT} at {tuple(round(c, 3) for c in b.head_local)}, "
        f"blade(+Z) {tuple(round(c, 2) for c in axes.col[2])}, edge(-Y) {tuple(round(-c, 2) for c in axes.col[1])}")


# ----- clip plumbing ------------------------------------------------------------------------------------------

def assign(action):
    anim = arm.animation_data or arm.animation_data_create()
    anim.action = action
    if action is not None and action.slots:
        anim.action_slot = action.slots[0]


def reset_pose():
    for pb in P:
        pb.rotation_mode = "QUATERNION"
        pb.location = (0.0, 0.0, 0.0)
        pb.rotation_quaternion = (1.0, 0.0, 0.0, 0.0)
        pb.scale = (1.0, 1.0, 1.0)


def snapshot(action, frame):
    """{bone: (location, quaternion)} of every bone, `action` evaluated at `frame` (subframes allowed)."""
    reset_pose()  # channels the action does not key stay at rest
    assign(action)
    whole = math.floor(frame)
    scene.frame_set(whole, subframe=frame - whole)
    return {pb.name: (pb.location.copy(), pb.rotation_quaternion.copy().normalized()) for pb in P}


def aligned(q, reference):
    """q or -q, whichever is on the same hemisphere as `reference` (so per-component curves do not flip)."""
    return q if q.dot(reference) >= 0.0 else -q


def lerp_pose(a, b, t):
    out = {}
    for name, (la, qa) in a.items():
        lb, qb = b[name]
        out[name] = (la.lerp(lb, t), qa.slerp(aligned(qb, qa), t))
    return out


def make_action(name, keys, interpolation="LINEAR"):
    """keys: [(frame, pose)] -> a new fake-user action keying location + rotation of every bone."""
    old = bpy.data.actions.get(name)
    if old is not None:
        bpy.data.actions.remove(old)
    act = bpy.data.actions.new(name)
    act.use_fake_user = True
    assign(act)
    previous = {}
    for frame, pose in keys:
        for pb in P:
            loc, q = pose[pb.name]
            q = aligned(q, previous.get(pb.name, q))
            previous[pb.name] = q
            pb.location = loc
            pb.rotation_quaternion = q
            pb.keyframe_insert("location", frame=frame, group=pb.name)
            pb.keyframe_insert("rotation_quaternion", frame=frame, group=pb.name)
    for layer in act.layers:
        for strip in layer.strips:
            for bag in strip.channelbags:
                for fc in bag.fcurves:
                    for kp in fc.keyframe_points:
                        kp.interpolation = interpolation
    assign(None)
    reset_pose()
    return act


def resample(source, frames, loop):
    """`source` resampled onto frames 0..frames. Keyed at least once per source frame (sub-frame keys when the clip
    is sped up), so no source pose is skipped. A loop gets its end-to-start mismatch spread linearly over the clip,
    so the last key equals the first."""
    start, end = source.frame_range
    count = max(frames, math.ceil(end - start))
    poses = [snapshot(source, start + (end - start) * k / count) for k in range(count + 1)]
    if loop:
        first, last = poses[0], poses[-1]
        for k, pose in enumerate(poses):
            w = k / count
            fixed = {}
            for name, (loc, q) in pose.items():
                dl = last[name][0] - first[name][0]
                # Rotation: remove the same fraction of the end-to-start rotation difference.
                qd = aligned(last[name][1], first[name][1]) @ first[name][1].inverted()
                correction = Quaternion().slerp(qd, w).inverted()
                fixed[name] = (loc - dl * w, (correction @ q).normalized())
            poses[k] = fixed
    return [(frames * k / count, pose) for k, pose in enumerate(poses)]


def stance_speed(source):
    """Mean speed of the planted ankle over the clip, m/s: the ground speed the clip was animated for."""
    start, end = source.frame_range
    steps = int((end - start) * 4)
    dt = (end - start) / steps / FPS
    tracks = {foot: [] for foot in FEET}
    for k in range(steps + 1):
        snapshot(source, start + (end - start) * k / steps)
        bpy.context.view_layer.update()
        for foot in FEET:
            tracks[foot].append((arm.matrix_world @ P[foot].head).copy())
    speeds = []
    for foot, points in tracks.items():
        floor = min(p.z for p in points)
        for k in range(1, len(points) - 1):
            if points[k].z <= floor + CONTACT_BAND:
                d = points[k + 1] - points[k - 1]
                speeds.append(math.hypot(d.x, d.y) / (2.0 * dt))
    return sum(speeds) / len(speeds)


def idle():
    source = bpy.data.actions["S_Idle"]
    start, end = source.frame_range
    frames = round(end - start)
    act = make_action("s_idle", resample(source, frames, loop=True))
    log(f"s_idle <- S_Idle: {frames} frames ({frames / FPS:.3f} s), loop seam closed")
    return act


def locomotion(name, source_name, target_speed):
    source = bpy.data.actions[source_name]
    start, end = source.frame_range
    native = stance_speed(source)
    rate = target_speed / native
    frames = max(2, round((end - start) / rate))
    act = make_action(name, resample(source, frames, loop=True))
    log(f"{name} <- {source_name}: planted foot {native:.2f} m/s, played x{rate:.3f} for {target_speed:.2f} m/s: "
        f"{frames} frames ({frames / FPS:.3f} s per cycle)")
    return act


def jump():
    airtime = 2.0 * JUMP_SPEED / GRAVITY
    frames = round(airtime * FPS)
    pre = snapshot(bpy.data.actions["S_PreJump"], 0.0)
    up = snapshot(bpy.data.actions["S_Jump"], 0.0)
    down = snapshot(bpy.data.actions["S_Fall"], 0.0)
    apex = frames * 0.5
    keys = [
        (0.0, lerp_pose(pre, up, 0.45)),     # leaving the ground: still half crouched from the push-off
        (round(frames * 0.15), up),          # knees tucked while rising
        (round(apex - 1.0), up),
        (round(apex + 3.0), down),           # past the apex: legs reach for the ground
        (float(frames), down),               # touchdown: the locomotion clip fades back in from here
    ]
    act = make_action("s_jump", keys, interpolation="BEZIER")
    log(f"s_jump <- S_PreJump/S_Jump/S_Fall: {frames} frames ({frames / FPS:.3f} s = airtime {airtime:.3f} s)")
    return act


def attack():
    source = bpy.data.actions["S_Attack01"]
    start, end = source.frame_range
    frames = round((end - start) / ATTACK_RATE)
    act = make_action("s_attack", resample(source, frames, loop=False))
    log(f"s_attack <- S_Attack01 x{ATTACK_RATE}: {frames} frames ({frames / FPS:.3f} s)")
    return act


def main():
    save = "--no-save" not in (sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else [])
    ensure_socket()
    idle()
    locomotion("s_walk", "S_Walk", WALK_SPEED)
    locomotion("s_run", "S_Dash", RUN_SPEED)
    jump()
    attack()
    assign(bpy.data.actions["s_idle"])
    scene.frame_set(0)
    if save:
        bpy.ops.wm.save_mainfile(compress=True)
        log(f"saved {bpy.data.filepath}")


if __name__ == "__main__":
    main()
