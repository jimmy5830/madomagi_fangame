"""Authors Mami's game clips (mami_idle, mami_walk, mami_run, mami_jump, mami_musket_*, mami_ribbon_*) and her musket
socket in Mami.blend.

Runs after author_import.py, on the .blend it wrote (the imported Mami_* clips stay untouched as source material):
    blender -b --factory-startup Tools/Soulgem/Assets/Player/mami-tomoe/source/Mami.blend \
        --python Tools/Soulgem/Assets/Player/mami-tomoe/author_clips.py [-- --no-save]

Only the mami_* clips are cooked (Client/CMakeLists.txt passes --actions). Same recipe as Sayaka's author_clips.py
(same exporter, same rig layout, only the bone suffixes differ):

    mami_idle   <- Mami_Idle      loop; the small end-to-start mismatch is spread over the clip, so it loops seamlessly
    mami_walk   <- Mami_Walk      loop, retimed so the planted foot slides back at game::MovementTuning::kWalkSpeed
    mami_run    <- Mami_Dash      loop, retimed the same way to kMoveSpeed (Left Shift)
    mami_jump   <- Mami_PreJump, Mami_Jump, Mami_Fall   one-shot over the jump's airtime (2 * kJumpSpeed / kGravity)
    mami_musket_raise <- Mami_Idle + the aim pose  one-shot, RAISE_SECONDS: the left arm lifts the musket to the aim
    mami_musket_aim   <- the aim pose   loop: held in both hands, chest high, the barrel level along her facing:
                left hand on the grip, right palm under the fore-stock (two-bone IK per arm); a slight sway
    mami_musket_fire  <- the aim pose   one-shot, FIRE_SECONDS: the recoil kicks the barrel up about the grip on its
                first frame (both hands stay on it) and settles back onto the aim
    mami_ribbon_throw <- Mami_SupportAttack  one-shot, THROW_SECONDS of it at its own speed, cut so the right arm's
                thrust peaks THROW_RELEASE in: the ribbon leaves her hand there (RibbonGrapple::kReleaseSeconds)
    mami_ribbon_fly   <- Mami_Fall, Mami_Jump  loop: hanging from the ribbon while it pulls her (arms up on it, legs
                swinging a little toward the tuck)

Mami is the Musket Gunner (MamiBase, Client MusketGunner): her musket (Tools/Soulgem/Assets/musket/Musket.blend) is a
separate model held on Socket.Musket in her LEFT hand; while aiming her right hand supports it. The musket clips only drive Spine1_05 and below in game (the
upper-body mask), so her legs keep walking while she aims, like Madoka drawing her bow. Their lengths are the Client
MusketGunner state times: RAISE_SECONDS = kRaiseSeconds, FIRE_SECONDS = kFireSeconds.

Socket.Musket: a deform bone without vertex weights (kept in the cooked palette, moves nothing) under LeftHand_011, at
the importer's left-hand effector Eff1_013 (where the fist closes). Its axes ARE the musket's axes (Musket.blend:
origin = the stock's wrist, barrel -Y, top +Z), chosen so that in Mami_Idle's first frame the musket hangs in a low
carry, barrel IDLE_BARREL (down and a little forward); the aim pose turns her hand so the barrel points her forward.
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

STRIKE_BONE = "Eff2_019"  # right-hand effector: the thrust of Mami_SupportAttack (ribbon throw)
STRIKE_WINDOW = 0.5       # of the clip: the thrust's peak is searched in its first half
THROW_RELEASE = 0.30   # s into mami_ribbon_throw: = Client RibbonGrapple::kReleaseSeconds
THROW_SECONDS = 0.90   # mami_ribbon_throw length; the arm stays out after the thrust while the ribbon flies
FLY_SECONDS = 0.60     # one swing of mami_ribbon_fly
FLY_SWING = 0.35       # how far the legs swing from the Fall pose toward the Jump tuck
FEET = ("LeftFoot_030", "RightFoot_033")
CONTACT_BAND = 0.025    # m above the lowest ankle height that still counts as planted

# Musket (Client/src/Gameplay/MusketGunner.h). Directions are in armature space: Mami faces -Y, her left is +X.
SOCKET = "Socket.Musket"
SOCKET_PARENT = "LeftHand_011"
SOCKET_AT = "Eff1_013"           # grip point: the importer's left-hand effector bone
IDLE_BARREL = (0.12, -0.50, -0.86)  # barrel in Mami_Idle's first frame: down along her left leg, a little forward
AIM_BARREL = (-0.03, -1.0, 0.0)     # barrel in the aim pose: level, her forward (a hair toward her centre line)
AIM_TWIST = 38.0                 # degrees about Z: the chest turns her right (support) shoulder forward, so the
                                 # right hand reaches the fore-stock (her arms are short for a 1.1 m musket)
AIM_GRIP = (0.17, -0.27, 1.22)   # where the left hand holds the grip (Socket.Musket) in the aim pose: chest high, in
                                 # front of her left shoulder, the butt tucked back under her left arm
SUPPORT_AT = (0.0, -0.18, -0.035)  # in the musket's axes: where the right palm (Eff2_019) cradles the fore-stock, under
                                   # the barrel 0.18 m ahead of the grip (author_musket.py STOCK: bottom ~-0.02 there)
LEFT_ELBOW = (0.6, 0.2, -1.0)    # IK pole: which way each elbow bends (down, a little out)
RIGHT_ELBOW = (-0.6, 0.2, -1.0)
SUPPORT_HAND = (0.35, -1.0, 0.15)  # wrist -> palm of the right hand, in the musket's axes (-Y the barrel, +X her
                                   # left, +Z its top): along the barrel, turned in under it
RAISE_SECONDS = 0.20             # kRaiseSeconds
FIRE_SECONDS = 0.30              # kFireSeconds
RECOIL = (9.0, 0.035, 3.0)       # the shot's kick: barrel up (deg, about the grip), grip pushed back (m), chest rocks
                                 # back (deg); both hands stay on the musket

arm = next(o for o in bpy.data.objects if o.type == "ARMATURE")
scene = bpy.context.scene
FPS = scene.render.fps / scene.render.fps_base
P = arm.pose.bones


def log(message):
    print(f"[author_clips] {message}", flush=True)


# ----- clip plumbing (as in sayaka-miki/author_clips.py) --------------------------------------------------------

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


def resample(source, frames, loop, start=None, end=None):
    """`source` (or its frames start..end) resampled onto frames 0..frames. Keyed at least once per source frame
    (sub-frame keys when the clip is sped up), so no source pose is skipped. A loop gets its end-to-start mismatch
    spread linearly over the clip, so the last key equals the first."""
    start = source.frame_range[0] if start is None else start
    end = source.frame_range[1] if end is None else end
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


def bone_track(source, bone, steps):
    """World positions of `bone`'s head at steps + 1 evenly spaced frames over the clip, and the time step (s)."""
    start, end = source.frame_range
    points = []
    for k in range(steps + 1):
        snapshot(source, start + (end - start) * k / steps)
        bpy.context.view_layer.update()
        points.append((arm.matrix_world @ P[bone].head).copy())
    return points, (end - start) / steps / FPS


def stance_speed(source):
    """Mean speed of the planted ankle over the clip, m/s: the ground speed the clip was animated for."""
    start, end = source.frame_range
    steps = int((end - start) * 4)
    speeds = []
    for foot in FEET:
        points, dt = bone_track(source, foot, steps)
        floor = min(p.z for p in points)
        for k in range(1, len(points) - 1):
            if points[k].z <= floor + CONTACT_BAND:
                d = points[k + 1] - points[k - 1]
                speeds.append(math.hypot(d.x, d.y) / (2.0 * dt))
    return sum(speeds) / len(speeds)


def strike_seconds(source):
    """Time (s, at the clip's own speed, from its start) at which STRIKE_BONE moves fastest within the clip's first
    STRIKE_WINDOW."""
    start, end = source.frame_range
    steps = int((end - start) * 4)
    points, dt = bone_track(source, STRIKE_BONE, steps)
    last = int(steps * STRIKE_WINDOW)
    speeds = [((points[k + 1] - points[k - 1]).length / (2.0 * dt), k) for k in range(1, last)]
    return max(speeds)[1] * dt


# ----- musket socket and aim pose -------------------------------------------------------------------------------

def update():
    bpy.context.view_layer.update()


def apply_pose(pose):
    """Puts `pose` (a snapshot) on the rig, with no action assigned, so the bones can be edited from it."""
    assign(None)
    for pb in P:
        pb.rotation_mode = "QUATERNION"
        loc, q = pose.get(pb.name, (Vector(), Quaternion()))
        pb.location = loc
        pb.rotation_quaternion = q
        pb.scale = (1.0, 1.0, 1.0)
    update()


def current_pose():
    return {pb.name: (pb.location.copy(), pb.rotation_quaternion.copy().normalized()) for pb in P}


def turn_bone(name, rotation):
    """Turns bone `name` by `rotation` (3x3, armature space) about its head; its children follow."""
    pb = P[name]
    m = pb.matrix.copy()
    turned = (rotation @ m.to_3x3()).to_4x4()
    turned.translation = m.translation
    pb.matrix = turned
    update()


def point_bone(name, child, direction):
    """Turns bone `name` so the segment from its head to `child`'s head points along `direction` (the importer's bones
    all point +Z at rest, so the bone's own Y axis says nothing about where the limb goes)."""
    current = (P[child].head - P[name].head).normalized()
    turn_bone(name, current.rotation_difference(Vector(direction).normalized()).to_matrix())


def musket_frame(barrel):
    """Socket axes (columns) that put the musket's barrel (its -Y) along `barrel`, its top (+Z) as near up as it goes."""
    barrel = Vector(barrel).normalized()
    up = Vector((0.0, 0.0, 1.0))
    top = (up - barrel * up.dot(barrel)).normalized()
    y = -barrel
    return Matrix((y.cross(top), y, top)).transposed()


def ensure_socket():
    """Socket.Musket under the left hand at its effector, its axes chosen in Mami_Idle's first frame (IDLE_BARREL)."""
    global P
    apply_pose(snapshot(bpy.data.actions["Mami_Idle"], 0.0))
    hand_idle = P[SOCKET_PARENT].matrix.to_3x3()
    grip = hand_idle.inverted() @ musket_frame(IDLE_BARREL)  # socket axes relative to the hand, fixed from here on
    bpy.context.view_layer.objects.active = arm
    bpy.ops.object.mode_set(mode="EDIT")
    eb = arm.data.edit_bones
    hand = eb[SOCKET_PARENT]
    bone = eb.get(SOCKET) or eb.new(SOCKET)
    bone.head = eb[SOCKET_AT].head.copy()
    bone.tail = bone.head + Vector((0.0, 0.0, 0.1))
    m = (hand.matrix.to_3x3() @ grip).to_4x4()
    m.translation = bone.head
    bone.matrix = m
    bone.length = 0.1
    bone.parent = hand
    bone.use_connect = False
    bone.use_deform = True  # kept in the cooked palette; no vertex group, so it moves nothing
    bpy.ops.object.mode_set(mode="OBJECT")
    P = arm.pose.bones  # the pose bones are rebuilt when the armature leaves edit mode
    reset_pose()
    b = arm.data.bones[SOCKET]
    axes = b.matrix_local.to_3x3()
    log(f"{SOCKET} under {SOCKET_PARENT} at {tuple(round(c, 3) for c in b.head_local)}, "
        f"barrel(-Y) {tuple(round(-c, 2) for c in axes.col[1])}, top(+Z) {tuple(round(c, 2) for c in axes.col[2])}")


def reach(upper, fore, hand, target, pole):
    """Two-bone IK: bends `upper` (shoulder -> elbow) and `fore` (elbow -> wrist) so `hand`'s head (the wrist) lands on
    `target`, the elbow bending toward `pole`. Out of reach, the arm points straight at it."""
    shoulder = P[upper].head.copy()
    a = (P[fore].head - shoulder).length
    b = (P[hand].head - P[fore].head).length
    to = Vector(target) - shoulder
    d = min(max(to.length, abs(a - b) + 1e-4), a + b - 1e-4)
    axis = to.normalized()
    side = Vector(pole) - axis * Vector(pole).dot(axis)
    cos = (a * a + d * d - b * b) / (2.0 * a * d)
    elbow = shoulder + (axis * cos + side.normalized() * math.sqrt(max(0.0, 1.0 - cos * cos))) * a
    point_bone(upper, fore, elbow - shoulder)
    point_bone(fore, hand, Vector(target) - P[fore].head)


def aim_pose(recoil=0.0):
    """Mami_Idle's first frame with the chest turned AIM_TWIST, the head kept on the target and the musket held in both
    hands: level along her facing, the left hand on the grip at AIM_GRIP, the right palm under the fore-stock
    (SUPPORT_AT). `recoil` (0..1, negative dips the barrel) adds that much of the shot's kick (RECOIL): the musket
    turns up about the grip and comes back, the chest rocks back, and both arms follow it."""
    apply_pose(snapshot(bpy.data.actions["Mami_Idle"], 0.0))
    twist = math.radians(AIM_TWIST)
    kick, push, rock = RECOIL
    turn_bone("Spine1_05", Matrix.Rotation(twist, 3, "Z"))
    turn_bone("Spine2_06", Matrix.Rotation(-math.radians(rock) * recoil, 3, "X"))  # -X turn: the chest leans back
    turn_bone("Neck_020", Matrix.Rotation(-0.6 * twist, 3, "Z"))
    turn_bone("Head_021", Matrix.Rotation(-0.4 * twist, 3, "Z"))

    # Where the musket goes: the barrel turned up by the kick about the axis across it, the grip pushed back.
    level = Vector(AIM_BARREL).normalized()
    barrel = Matrix.Rotation(math.radians(kick) * recoil, 3, level.cross(Vector((0.0, 0.0, 1.0)))) @ level
    gun = musket_frame(barrel)
    grip = Vector(AIM_GRIP) - level * push * recoil

    # Left hand: the socket is fixed in the hand, so the wanted socket placement gives the wanted wrist; reach it, then
    # turn the hand so the socket's axes are the musket's (twice: turning the hand moves the socket off the grip).
    for _ in range(2):
        socket = P[SOCKET].matrix
        in_hand = P[SOCKET_PARENT].matrix.inverted() @ socket
        want = gun.to_4x4()
        want.translation = grip
        reach("LeftArm_09", "LeftForeArm_010", SOCKET_PARENT, (want @ in_hand.inverted()).translation, LEFT_ELBOW)
        turn_bone(SOCKET_PARENT, gun @ P[SOCKET].matrix.to_3x3().inverted())

    # Right hand: the palm (Eff2_019) on the fore-stock, the hand laid along the barrel (SUPPORT_HAND, in the gun's
    # axes: x across, -y along the barrel, z its top).
    palm = grip + gun @ Vector(SUPPORT_AT)
    lay = (gun @ Vector(SUPPORT_HAND)).normalized()
    for _ in range(3):  # the palm sits off the wrist: reach, lay the hand, correct by the miss
        span = (P["Eff2_019"].head - P["RightHand_017"].head).length
        reach("RightArm_015", "RightForeArm_016", "RightHand_017", palm - lay * span, RIGHT_ELBOW)
        point_bone("RightHand_017", "Eff2_019", lay)
    miss_left = (P[SOCKET].head - grip).length
    miss_right = (P["Eff2_019"].head - palm).length
    if max(miss_left, miss_right) > 0.01:
        log(f"aim pose (recoil {recoil:+.2f}): hands off the musket by {miss_left:.3f} / {miss_right:.3f} m")
    pose = current_pose()
    reset_pose()
    return pose


# ----- clips ----------------------------------------------------------------------------------------------------

def idle():
    source = bpy.data.actions["Mami_Idle"]
    start, end = source.frame_range
    frames = round(end - start)
    act = make_action("mami_idle", resample(source, frames, loop=True))
    log(f"mami_idle <- Mami_Idle: {frames} frames ({frames / FPS:.3f} s), loop seam closed")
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
    pre = snapshot(bpy.data.actions["Mami_PreJump"], 0.0)
    up = snapshot(bpy.data.actions["Mami_Jump"], 0.0)
    down = snapshot(bpy.data.actions["Mami_Fall"], 0.0)
    apex = frames * 0.5
    keys = [
        (0.0, lerp_pose(pre, up, 0.45)),     # leaving the ground: still half crouched from the push-off
        (round(frames * 0.15), up),          # knees tucked while rising
        (round(apex - 1.0), up),
        (round(apex + 3.0), down),           # past the apex: legs reach for the ground
        (float(frames), down),               # touchdown: the locomotion clip fades back in from here
    ]
    act = make_action("mami_jump", keys, interpolation="BEZIER")
    log(f"mami_jump <- Mami_PreJump/Jump/Fall: {frames} frames ({frames / FPS:.3f} s = airtime {airtime:.3f} s)")
    return act


def musket_clips():
    aim = aim_pose()
    idle = snapshot(bpy.data.actions["Mami_Idle"], 0.0)

    frames = round(RAISE_SECONDS * FPS)
    make_action("mami_musket_raise",
                [(0.0, idle), (frames * 0.5, lerp_pose(idle, aim, 0.7)), (float(frames), aim)], interpolation="BEZIER")
    log(f"mami_musket_raise: {frames} frames ({frames / FPS:.3f} s), Mami_Idle -> aim (chest {AIM_TWIST:+.0f} deg)")

    sway = aim_pose(recoil=-0.08)  # the barrel a hair low: a slow breath under the aim
    frames = round(1.0 * FPS)
    make_action("mami_musket_aim", [(0.0, aim), (frames * 0.5, sway), (float(frames), aim)], interpolation="BEZIER")
    log(f"mami_musket_aim: {frames} frames loop")

    kick = aim_pose(recoil=1.0)
    frames = round(FIRE_SECONDS * FPS)
    make_action("mami_musket_fire",
                [(0.0, aim), (1.0, kick), (frames * 0.4, lerp_pose(aim, kick, 0.25)), (float(frames), aim)],
                interpolation="BEZIER")
    log(f"mami_musket_fire: {frames} frames ({frames / FPS:.3f} s), kick (barrel deg, push m, chest deg) {RECOIL} on frame 1")


def ribbon_throw():
    source = bpy.data.actions["Mami_SupportAttack"]
    start, end = source.frame_range
    thrust = strike_seconds(source)
    first = start + (thrust - THROW_RELEASE) * FPS
    last = first + THROW_SECONDS * FPS
    if first < start or last > end:
        raise RuntimeError(f"Mami_SupportAttack's thrust at {thrust:.3f} s leaves no {THROW_SECONDS} s throw around it")
    frames = round(THROW_SECONDS * FPS)
    act = make_action("mami_ribbon_throw", resample(source, frames, loop=False, start=first, end=last))
    log(f"mami_ribbon_throw <- Mami_SupportAttack {thrust - THROW_RELEASE:.3f}..{thrust - THROW_RELEASE + THROW_SECONDS:.3f} s: "
        f"{STRIKE_BONE} thrust at {THROW_RELEASE:.2f} s, {frames} frames ({frames / FPS:.3f} s)")
    return act


def ribbon_fly():
    hang = snapshot(bpy.data.actions["Mami_Fall"], 0.0)
    tuck = snapshot(bpy.data.actions["Mami_Jump"], 0.0)
    frames = round(FLY_SECONDS * FPS)
    keys = [(0.0, hang), (frames * 0.5, lerp_pose(hang, tuck, FLY_SWING)), (float(frames), hang)]
    act = make_action("mami_ribbon_fly", keys, interpolation="BEZIER")
    log(f"mami_ribbon_fly <- Mami_Fall / Mami_Jump: {frames} frames ({frames / FPS:.3f} s per swing)")
    return act


def main():
    save = "--no-save" not in (sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else [])
    ensure_socket()
    idle()
    locomotion("mami_walk", "Mami_Walk", WALK_SPEED)
    locomotion("mami_run", "Mami_Dash", RUN_SPEED)
    jump()
    musket_clips()
    ribbon_throw()
    ribbon_fly()
    old = bpy.data.actions.get("mami_attack")  # the empty-handed slash she had before the musket
    if old is not None:
        bpy.data.actions.remove(old)
    assign(bpy.data.actions["mami_idle"])
    scene.frame_set(0)
    if save:
        bpy.ops.wm.save_mainfile(compress=True)
        log(f"saved {bpy.data.filepath}")


if __name__ == "__main__":
    main()
