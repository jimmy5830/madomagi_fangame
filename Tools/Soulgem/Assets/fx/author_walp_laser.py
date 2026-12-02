"""Procedurally builds the Walpurgis boss laser (blue pillar beam) into a fresh scene and saves it as WalpLaser.blend.

The client plays it from the boss's replicated laser phase (Client/src/Gameplay/WalpLaserEffects.h; the pattern and
its hit test are shared, Common/Game/BossLaser.h). Four parts are cooked on their own (Client/CMakeLists.txt) so the
engine can place and animate each one independently:

    LaserCharge : a spiked crystal orb that gathers at the emitter on the boss's skirt rim (Charge / Lock)
    LaserMarker : the ground telegraph under the aim point: a ring with inward ticks (Charge / Lock)
    LaserBeam   : the pillar itself, a white-blue core wrapped by three twisting electric-blue fins (Fire)
    LaserImpact : the splash where the pillar meets the ground: a shock ring, a flat core and a crown of shards (Fire)
    LaserWeakPoint : the spent orb turned red after the beam (Exposed): a glowing red core in a cracked crimson
                  shell of stubby shards, circled by a target halo. Arrows on it deal double damage.

Run headless (no open scene is touched):
    blender -b --factory-startup --python Tools/Soulgem/Assets/fx/author_walp_laser.py -- \
        --out Tools/Soulgem/Assets/fx/source/WalpLaser.blend [--preview <png>]

Conventions (Blender space, cooked with --pivot object --forward=-Y --scale 1), like HitSpark.blend:
    +Z = up (engine +Y), -Y = engine +Z. Every part is authored at UNIT size and scaled by the engine:
    LaserBeam   : origin = the emitter; the pillar runs from y = 0 to y = -1 (engine +Z), radius 1 at the fin tips.
                  The engine stretches it to the emitter -> ground distance and its radius to the hit radius.
    LaserCharge : origin = the orb centre, spikes reach radius 1.
    LaserWeakPoint : origin = the orb centre, halo and shards reach radius 1 (the engine scales it to the weak point's
                  hit radius, BossLaserTuning::kWeakPointRadius).
    LaserMarker / LaserImpact : origin = the ground point, radius 1 on the ground plane, built just above z = 0
                  so they never z-fight the map floor.
Every part is a closed solid (no single-sided planes), so the cooked winding check (--strict) passes. Materials are
Emission shaders, so the cook marks them emissive (unlit, fog resistant). Colors are sRGB hex / 255.
"""

import math
import random
import sys

import bmesh
import bpy
from mathutils import Vector

SEED = 11

# Beam: core cylinder + helical fins (unit length along -Y, fin tips at radius 1).
BEAM_SIDES = 16
BEAM_CORE_RADIUS = 0.45
BEAM_STEPS = 96           # sweep resolution along the length
BEAM_FINS = 3
BEAM_TURNS = 4.0          # fin turns over the unit length (the engine stretches it to ~6-15 m)
FIN_INNER = 0.38
FIN_MID = 0.66
FIN_HALF_WIDTH = 0.11

# Charge orb.
ORB_RADIUS = 0.42
ORB_SPIKES = 16
SPIKE_LENGTH = (0.75, 1.0)
SPIKE_WIDTH = (0.06, 0.11)

# Weak point orb (exposed, red).
WEAK_CORE_RADIUS = 0.5
WEAK_SHARDS = 10
WEAK_SHARD_REACH = (0.78, 0.92)
WEAK_HALO = (0.88, 1.0)   # halo ring inner / outer radius

# Ground pieces.
GROUND_LIFT = 0.03        # m above the floor
RING_SEGMENTS = 48

DEEP_BLUE = (0x1E / 255, 0x6B / 255, 0xFF / 255, 1.0)      # #1E6BFF fins, marker ring
ELECTRIC_BLUE = (0x3F / 255, 0xA9 / 255, 0xFF / 255, 1.0)  # #3FA9FF spikes, shock ring
ICE_BLUE = (0x8F / 255, 0xD3 / 255, 0xFF / 255, 1.0)       # #8FD3FF crown shards, marker ticks
WHITE_BLUE = (0xE6 / 255, 0xF7 / 255, 0xFF / 255, 1.0)     # #E6F7FF core, orb, splash
HOT_RED = (0xFF / 255, 0x3B / 255, 0x2F / 255, 1.0)        # #FF3B2F weak point core
CRIMSON = (0xA8 / 255, 0x00 / 255, 0x1E / 255, 1.0)        # #A8001E cracked shell shards
EMBER = (0xFF / 255, 0x8A / 255, 0x5C / 255, 1.0)          # #FF8A5C target halo


def emission_material(name, color, strength=1.0):
    mat = bpy.data.materials.get(name) or bpy.data.materials.new(name)
    mat.use_nodes = True
    tree = mat.node_tree
    for node in list(tree.nodes):
        tree.nodes.remove(node)
    out = tree.nodes.new("ShaderNodeOutputMaterial")
    emission = tree.nodes.new("ShaderNodeEmission")
    emission.inputs["Color"].default_value = color
    emission.inputs["Strength"].default_value = strength
    tree.links.new(emission.outputs[0], out.inputs[0])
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


def finish(bm, name, materials):
    bmesh.ops.triangulate(bm, faces=bm.faces)
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
    mesh = bpy.data.meshes.new(name)
    bm.to_mesh(mesh)
    bm.free()
    for mat in materials:
        mesh.materials.append(mat)
    return replace_object(name, mesh)


def sweep(bm, sections, mat_index, closed_loop=False):
    """Skins a list of equal-length vertex rings (each a closed polygon) into a tube; caps both ends unless the
    sweep itself is a closed loop (a torus)."""
    rows = [[bm.verts.new(p) for p in ring] for ring in sections]
    n = len(rows[0])
    count = len(rows) if closed_loop else len(rows) - 1
    for i in range(count):
        r0, r1 = rows[i], rows[(i + 1) % len(rows)]
        for j in range(n):
            bm.faces.new((r0[j], r0[(j + 1) % n], r1[(j + 1) % n], r1[j])).material_index = mat_index
    if not closed_loop:
        bm.faces.new(list(reversed(rows[0]))).material_index = mat_index
        bm.faces.new(rows[-1]).material_index = mat_index


def annulus(bm, inner, outer, z0, z1, mat_index, segments=RING_SEGMENTS):
    """A flat ring with a rectangular cross-section, lying on the ground plane."""
    sections = []
    for i in range(segments):
        a = 2.0 * math.pi * i / segments
        c, s = math.cos(a), math.sin(a)
        sections.append([Vector((inner * c, inner * s, z0)), Vector((outer * c, outer * s, z0)),
                         Vector((outer * c, outer * s, z1)), Vector((inner * c, inner * s, z1))])
    sweep(bm, sections, mat_index, closed_loop=True)


def disc(bm, radius, z0, z1, mat_index, segments=RING_SEGMENTS):
    sections = [[Vector((radius * math.cos(2 * math.pi * k / segments), radius * math.sin(2 * math.pi * k / segments), z))
                 for k in range(segments)] for z in (z0, z1)]
    sweep(bm, sections, mat_index)


def bipyramid(bm, base, tip, width, depth, mat_index, twist=0.0):
    """A four-sided crystal shard from `base` to `tip`, widest a quarter of the way."""
    axis = (tip - base).normalized()
    helper = Vector((0, 0, 1)) if abs(axis.z) < 0.9 else Vector((1, 0, 0))
    u = axis.cross(helper).normalized()
    v = axis.cross(u).normalized()
    c, s = math.cos(twist), math.sin(twist)
    u, v = u * c + v * s, v * c - u * s
    mid = base + (tip - base) * 0.28
    b = bm.verts.new(base)
    t = bm.verts.new(tip)
    ring = [bm.verts.new(mid + u * width), bm.verts.new(mid + v * depth),
            bm.verts.new(mid - u * width), bm.verts.new(mid - v * depth)]
    for k in range(4):
        r0, r1 = ring[k], ring[(k + 1) % 4]
        bm.faces.new((b, r1, r0)).material_index = mat_index
        bm.faces.new((r0, r1, t)).material_index = mat_index


def build_beam():
    bm = bmesh.new()
    # Core: a straight cylinder, emitter (y = 0) to ground (y = -1).
    core = [[Vector((BEAM_CORE_RADIUS * math.cos(2 * math.pi * k / BEAM_SIDES), y,
                     BEAM_CORE_RADIUS * math.sin(2 * math.pi * k / BEAM_SIDES))) for k in range(BEAM_SIDES)]
            for y in (0.0, -1.0)]
    sweep(bm, core, 0)
    # Fins: a thin diamond cross-section (inner edge -> blade tip at radius 1) swept along a helix.
    for fin in range(BEAM_FINS):
        phase = 2.0 * math.pi * fin / BEAM_FINS
        sections = []
        for i in range(BEAM_STEPS + 1):
            t = i / BEAM_STEPS
            a = phase + BEAM_TURNS * 2.0 * math.pi * t
            radial = Vector((math.cos(a), 0.0, math.sin(a)))
            tangent = Vector((-math.sin(a), 0.0, math.cos(a)))
            y = Vector((0.0, -t, 0.0))
            sections.append([y + radial * FIN_INNER, y + radial * FIN_MID + tangent * FIN_HALF_WIDTH,
                             y + radial * 1.0, y + radial * FIN_MID - tangent * FIN_HALF_WIDTH])
        sweep(bm, sections, 1)
    return finish(bm, "LaserBeam", [emission_material("LaserCoreWhite", WHITE_BLUE),
                                    emission_material("LaserFinBlue", DEEP_BLUE)])


def build_charge():
    rng = random.Random(SEED)
    bm = bmesh.new()
    orb = bmesh.ops.create_icosphere(bm, subdivisions=2, radius=ORB_RADIUS)
    for face in {f for v in orb["verts"] for f in v.link_faces}:
        face.material_index = 0
    # Spikes along a Fibonacci sphere (evenly spread), jittered so the orb does not look machined.
    golden = math.pi * (3.0 - math.sqrt(5.0))
    for i in range(ORB_SPIKES):
        y = 1.0 - 2.0 * (i + 0.5) / ORB_SPIKES
        r = math.sqrt(max(0.0, 1.0 - y * y))
        a = golden * i + rng.uniform(-0.25, 0.25)
        d = Vector((r * math.cos(a), y, r * math.sin(a))).normalized()
        length = rng.uniform(*SPIKE_LENGTH)
        width = rng.uniform(*SPIKE_WIDTH)
        bipyramid(bm, d * (ORB_RADIUS * 0.6), d * length, width, width * 0.5, 1, rng.uniform(0, math.pi))
    return finish(bm, "LaserCharge", [emission_material("LaserOrbWhite", WHITE_BLUE),
                                      emission_material("LaserSpikeBlue", ELECTRIC_BLUE)])


def build_marker():
    bm = bmesh.new()
    z0, z1 = GROUND_LIFT, GROUND_LIFT + 0.03
    annulus(bm, 0.92, 1.0, z0, z1, 0)       # outer rim = the hit radius the beam will cover
    annulus(bm, 0.30, 0.35, z0, z1, 0)      # inner ring
    # Four inward arrowheads (closed wedge prisms) pointing at the aim point.
    for k in range(4):
        a = math.pi / 4 + k * math.pi / 2
        d = Vector((math.cos(a), math.sin(a), 0.0))
        side = Vector((-d.y, d.x, 0.0))
        tip, left, right = d * 0.50, d * 0.86 + side * 0.13, d * 0.86 - side * 0.13
        sweep(bm, [[tip + Vector((0, 0, z)), left + Vector((0, 0, z)), right + Vector((0, 0, z))] for z in (z0, z1)], 1)
    return finish(bm, "LaserMarker", [emission_material("LaserMarkerBlue", DEEP_BLUE),
                                      emission_material("LaserMarkerTick", ICE_BLUE)])


def build_impact():
    rng = random.Random(SEED + 1)
    bm = bmesh.new()
    disc(bm, 0.55, GROUND_LIFT, GROUND_LIFT + 0.05, 0)          # white-hot splash where the pillar lands
    annulus(bm, 0.82, 1.0, GROUND_LIFT, GROUND_LIFT + 0.08, 1)  # shock ring
    # Crown: shards leaning outward from the splash edge, like ice thrown up by the strike.
    shards = 12
    for i in range(shards):
        a = 2.0 * math.pi * (i + rng.uniform(-0.2, 0.2)) / shards
        d = Vector((math.cos(a), math.sin(a), 0.0))
        height = rng.uniform(0.55, 1.0)
        base = d * 0.5 + Vector((0, 0, GROUND_LIFT))
        tip = d * (0.5 + 0.45 * height) + Vector((0, 0, height))
        bipyramid(bm, base, tip, 0.09, 0.05, 2, rng.uniform(0, math.pi))
    return finish(bm, "LaserImpact", [emission_material("LaserSplashWhite", WHITE_BLUE),
                                      emission_material("LaserShockBlue", ELECTRIC_BLUE),
                                      emission_material("LaserShardIce", ICE_BLUE)])


def build_weak_point():
    rng = random.Random(SEED + 2)
    bm = bmesh.new()
    core = bmesh.ops.create_icosphere(bm, subdivisions=3, radius=WEAK_CORE_RADIUS)
    for face in {f for v in core["verts"] for f in v.link_faces}:
        face.material_index = 0
    # Cracked shell: stubby, thick shards breaking out of the core (the white orb's long spikes, burnt short).
    golden = math.pi * (3.0 - math.sqrt(5.0))
    for i in range(WEAK_SHARDS):
        y = 1.0 - 2.0 * (i + 0.5) / WEAK_SHARDS
        r = math.sqrt(max(0.0, 1.0 - y * y))
        a = golden * i + rng.uniform(-0.3, 0.3)
        d = Vector((r * math.cos(a), y, r * math.sin(a))).normalized()
        width = rng.uniform(0.14, 0.2)
        bipyramid(bm, d * (WEAK_CORE_RADIUS * 0.7), d * rng.uniform(*WEAK_SHARD_REACH), width, width * 0.7, 1,
                  rng.uniform(0, math.pi))
    # Target halo: a flat ring around the equator (the engine spins the orb, so it reads from any side).
    annulus(bm, WEAK_HALO[0], WEAK_HALO[1], -0.035, 0.035, 2)
    return finish(bm, "LaserWeakPoint", [emission_material("LaserWeakCore", HOT_RED),
                                         emission_material("LaserWeakShell", CRIMSON),
                                         emission_material("LaserWeakHalo", EMBER)])


def render_preview(path, parts):
    """The parts posed as in game: the orb high up, the pillar slanting down onto the marker and splash; the red
    weak point orb floats beside the white one for comparison."""
    beam, charge, marker, impact, weak = parts
    weak.location = Vector((0.0, 3.0, 8.8))
    weak.rotation_euler = (0.35, 0.0, 0.0)
    weak.scale = (1.2, 1.2, 1.2)
    emitter = Vector((0.0, 0.0, 8.8))
    ground = Vector((0.0, -9.0, 0.0))  # the player stands 9 m in front (Blender -Y)
    path_vec = ground - emitter
    beam.location = emitter
    beam.rotation_euler = path_vec.to_track_quat("-Y", "Z").to_euler()
    beam.scale = (0.7, path_vec.length, 0.7)
    charge.location = emitter
    charge.scale = (1.1, 1.1, 1.1)
    for obj in (marker, impact):
        obj.location = ground
        obj.scale = (1.1, 1.1, 1.1)
    impact.scale = (1.4, 1.4, 1.4)
    impact.location = ground + Vector((0.0, 0.0, 0.01))

    scene = bpy.context.scene
    world = scene.world or bpy.data.worlds.new("World")
    scene.world = world
    world.use_nodes = True
    background = next(n for n in world.node_tree.nodes if n.type == "BACKGROUND")
    background.inputs["Color"].default_value = (0.02, 0.025, 0.035, 1.0)
    cam_data = bpy.data.cameras.new("PreviewCam")
    cam = bpy.data.objects.new("PreviewCam", cam_data)
    scene.collection.objects.link(cam)
    cam.location = (21.0, 2.0, 6.0)
    direction = Vector((0.0, -4.0, 4.0)) - cam.location
    cam.rotation_euler = direction.to_track_quat("-Z", "Y").to_euler()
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
    scene.render.resolution_x = 640
    scene.render.resolution_y = 640
    scene.render.filepath = path
    bpy.ops.render.render(write_still=True)
    bpy.data.objects.remove(cam)
    bpy.data.cameras.remove(cam_data)
    for obj in parts:  # back to the authored pose: the cook reads the objects as they are saved
        obj.location = (0.0, 0.0, 0.0)
        obj.rotation_euler = (0.0, 0.0, 0.0)
        obj.scale = (1.0, 1.0, 1.0)


def main(argv):
    args = argv[argv.index("--") + 1:] if "--" in argv else []
    out = args[args.index("--out") + 1] if "--out" in args else None
    preview = args[args.index("--preview") + 1] if "--preview" in args else None

    if out is not None:  # headless: start from an empty scene
        for obj in list(bpy.data.objects):
            bpy.data.objects.remove(obj)
    parts = [build_beam(), build_charge(), build_marker(), build_impact(), build_weak_point()]
    for obj in parts:
        print(f"built {obj.name}: {len(obj.data.vertices)} verts, {len(obj.data.polygons)} faces, "
              f"dims {tuple(round(d, 3) for d in obj.dimensions)}")
    if preview is not None:
        render_preview(preview, parts)
    if out is not None:
        bpy.ops.wm.save_as_mainfile(filepath=out)
        print(f"saved {out}")


main(sys.argv)
