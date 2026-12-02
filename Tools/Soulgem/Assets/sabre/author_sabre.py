"""Procedurally builds Sayaka's sabre into a fresh scene and saves Sabre.blend.

One object, `Sabre`, kept apart from Sayaka.blend like the bow is from Madoka.blend: it is cooked on its own and
attached in the engine to a hand socket bone. Parts (all closed solids, so the cooked winding check passes):

    blade  : single-edged, curved toward the spine (sori), katana-like rounded point. Two-tone: the flat between the
             spine and the ridge line (shinogi) is dark steel, the bevel from the ridge to the edge is bright steel.
    runes  : glowing cyan glyphs on a dim teal inlay, on both flats near the guard (Emission -> cooked emissive).
    hilt   : gold guard (collar, lens-shaped plate, a spike on the spine side leaning toward the tip, a horn sweeping
             back toward the pommel), black oval grip, gold knuckle bow on the edge side that widens toward the pommel
             and turns in to meet it, gold pommel cap.

Run headless (no open scene is touched):
    blender -b --factory-startup --python Tools/Soulgem/Assets/sabre/author_sabre.py -- \
        --out Tools/Soulgem/Assets/sabre/source/Sabre.blend [--preview <png>]

Conventions (Blender space, metres, cooked with --pivot object --forward=-Y --scale 1), like Bow.blend:
    origin = the grip where the sword hand closes (HAND_GAP below the guard), the blade points +Z, the cutting edge
    faces -Y (forward, engine +Z), the flats face +/-X; the knuckle bow is on the edge side, as on a real sabre.
Material colors are sRGB hex / 255 (the client uses cooked base colors as-is).
"""

import math
import sys

import bmesh
import bpy
from mathutils import Matrix, Vector

# ----- Proportions (metres), measured off the reference at blade length 0.78 m ---------------------------------
BLADE_LENGTH = 0.78
BLADE_WIDTH = (0.048, 0.038)   # spine to edge: at the guard, where the point starts
POINT_START = 0.84             # fraction of the blade where the point (kissaki) begins
SORI_DEGREES = 6.5             # the tip turns this far toward the spine (+Y) relative to the grip axis
RIDGE = 0.46                   # ridge line, fraction of the width from the spine
THICKNESS = (0.0060, 0.0085, 0.0012)  # spine, ridge, edge (at the guard; x0.55 at the tip)
BLADE_RINGS = 40               # cross-sections along the straight part
POINT_RINGS = 14               # ... and along the point

RUNE_START, RUNE_END = 0.025, 0.29   # fraction of the blade covered by the glyphs
RUNE_TEXT = "CHCOCI"
RUNE_HEIGHT = 0.78             # glyph height, fraction of the spine-to-ridge band
RUNE_FILL = 0.92               # glyph width, fraction of its cell
RUNE_STROKE = 0.0021           # half width of a glyph stroke
RUNE_RAISE = 0.0007            # how far the glyphs stand off the flat

COLLAR_LENGTH = 0.028          # gold collar (habaki) around the blade root
GUARD_THICKNESS = 0.020        # guard plate along the sword axis
GUARD_SPAN = (0.048, 0.036)    # guard plate half extent toward the spine / the edge
GUARD_DEPTH = 0.019            # guard plate half thickness across the flats (X)
SPIKE_TIP = (0.090, 0.045)     # spine-side spike tip (y, z), leaning toward the blade
SPIKE_HALF = (0.011, 0.020)    # spike base half thickness (X), half width
HORN = ((0.030, -0.006), (0.098, 0.010), (0.070, -0.064))  # back-swept horn: base, control, tip (y, z) bezier
HORN_HALF = (0.011, 0.024)

GRIP_LENGTH = 0.30             # guard to pommel
GRIP_HALF = (0.020, 0.026)     # oval half widths (X, Y) at the guard; the middle swells by GRIP_SWELL
GRIP_SWELL = 1.08
GRIP_TAPER = 0.84              # half widths at the pommel end, relative to the guard end
HAND_GAP = 0.055               # origin: this far below the guard

KNUCKLE_BOW = [                # (y, z below the guard) centre line, edge side; widens toward the pommel, then
    (-0.030, -0.010), (-0.050, -0.026), (-0.060, -0.055), (-0.068, -0.110),   # turns in to end inside the pommel
    (-0.082, -0.180), (-0.098, -0.250)]
KNUCKLE_TURN = (-0.096, -0.044, -0.030)   # y of the corner below the grip end, the inward run, the end in the pommel
KNUCKLE_HALF = (0.0075, 0.0065)   # bar half thickness (X), half width (in the YZ plane)
POMMEL = ((-0.040, 0.034), 0.040, 0.023)  # y range, length along -Z, half thickness X

RING = 12

DARK_STEEL = (0x2C / 255, 0x30 / 255, 0x37 / 255, 1.0)   # #2C3037 flats
BRIGHT_STEEL = (0xEE / 255, 0xF1 / 255, 0xF4 / 255, 1.0)  # #EEF1F4 edge bevel
RUNE_CYAN = (0x4D / 255, 0xF2 / 255, 0xFF / 255, 1.0)     # #4DF2FF glyphs (emissive)
RUNE_INLAY = (0x0B / 255, 0x4C / 255, 0x58 / 255, 1.0)    # #0B4C58 dim glowing inlay behind the glyphs (emissive)
GOLD = (0xE9 / 255, 0xC8 / 255, 0x1E / 255, 1.0)          # #E9C81E hilt
GRIP_BLACK = (0x16 / 255, 0x16 / 255, 0x18 / 255, 1.0)    # #161618 grip

M_DARK, M_EDGE, M_RUNE, M_GOLD, M_GRIP, M_INLAY = range(6)


# ----------------------------------------------------------------------------------------------- helpers

def lit_material(name, color, roughness=0.5, metallic=0.0):
    mat = bpy.data.materials.get(name) or bpy.data.materials.new(name)
    mat.use_nodes = True
    bsdf = next(n for n in mat.node_tree.nodes if n.type == "BSDF_PRINCIPLED")
    inputs = {s.identifier: s for s in bsdf.inputs}
    inputs["Base Color"].default_value = color
    inputs["Roughness"].default_value = roughness
    inputs["Metallic"].default_value = metallic
    mat.diffuse_color = color
    return mat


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


def sweep(bm, sections, mat_index, closed_loop=False, tip=None, face_materials=None):
    """Skins equal-length vertex rings into a tube. Caps both ends (or ends in a single `tip` vertex) unless the
    sweep is a closed loop. face_materials[j] overrides the material of the side faces between ring vertex j, j+1."""
    rows = [[bm.verts.new(p) for p in ring] for ring in sections]
    n = len(rows[0])
    count = len(rows) if closed_loop else len(rows) - 1
    for i in range(count):
        r0, r1 = rows[i], rows[(i + 1) % len(rows)]
        for j in range(n):
            face = bm.faces.new((r0[j], r0[(j + 1) % n], r1[(j + 1) % n], r1[j]))
            face.material_index = face_materials[j] if face_materials else mat_index
    if closed_loop:
        return
    bm.faces.new(list(reversed(rows[0]))).material_index = mat_index
    if tip is None:
        bm.faces.new(rows[-1]).material_index = mat_index
    else:
        t = bm.verts.new(tip)
        for j in range(n):
            face = bm.faces.new((rows[-1][j], rows[-1][(j + 1) % n], t))
            face.material_index = face_materials[j] if face_materials else mat_index


def oval(center, half_a, half_b, axis_a, axis_b, count=RING):
    return [center + axis_a * (half_a * math.cos(2 * math.pi * k / count))
            + axis_b * (half_b * math.sin(2 * math.pi * k / count)) for k in range(count)]


def bezier(p0, p1, p2, t):
    return p0 * (1 - t) ** 2 + p1 * (2 * t * (1 - t)) + p2 * t * t


def tapered_horn(bm, points, half_x, half_w, mat_index, tip_scale=0.0):
    """A flat horn along a centre line in the YZ plane: X thickness half_x, in-plane half width half_w at the base,
    narrowing to tip_scale * those at the last point (0 = sharp)."""
    sections = []
    n = len(points)
    for i, p in enumerate(points):
        a = points[min(n - 1, i + 1)] - points[max(0, i - 1)]
        a.normalize()
        side = Vector((0.0, -a.z, a.y))  # in-plane normal of the centre line
        f = 1.0 - (1.0 - tip_scale) * (i / (n - 1)) ** 1.3
        sections.append(oval(p, half_x * f, half_w * f, Vector((1, 0, 0)), side, 8))
    if tip_scale > 0.0:
        sweep(bm, sections, mat_index)
    else:
        sweep(bm, sections[:-1], mat_index, tip=points[-1])


# ----------------------------------------------------------------------------------------------- blade

def sori(s):
    """Spine offset toward +Y at distance s along the blade (quadratic: the tip turns SORI_DEGREES)."""
    k = math.tan(math.radians(SORI_DEGREES)) / (2.0 * BLADE_LENGTH)
    return k * s * s, 2.0 * k * s


def blade_frame(u):
    """(spine point, across unit vector toward the edge, width, thickness scale) at blade fraction u."""
    s = u * BLADE_LENGTH
    offset, slope = sori(s)
    spine = Vector((0.0, BLADE_WIDTH[0] * 0.5 + offset, COLLAR_LENGTH * 0.4 + s))
    across = Vector((0.0, -1.0, slope)).normalized()
    if u <= POINT_START:
        width = BLADE_WIDTH[0] + (BLADE_WIDTH[1] - BLADE_WIDTH[0]) * (u / POINT_START)
    else:  # rounded point: the edge sweeps up to meet the spine
        t = (u - POINT_START) / (1.0 - POINT_START)
        width = BLADE_WIDTH[1] * (1.0 - t * t)
    return spine, across, width, 1.0 - 0.45 * u


def flat_x(b, width, scale):
    """Half thickness of the blade at distance b from the spine (flats are planar spine -> ridge -> edge)."""
    ridge = RIDGE * width
    if b <= ridge:
        f = b / ridge if ridge > 0 else 0.0
        return 0.5 * scale * (THICKNESS[0] + (THICKNESS[1] - THICKNESS[0]) * f)
    f = (b - ridge) / max(width - ridge, 1e-9)
    return 0.5 * scale * (THICKNESS[1] + (THICKNESS[2] - THICKNESS[1]) * f)


def build_blade(bm):
    us = [POINT_START * i / BLADE_RINGS for i in range(BLADE_RINGS + 1)]
    us += [POINT_START + (1.0 - POINT_START) * i / POINT_RINGS for i in range(1, POINT_RINGS)]
    sections = []
    for u in us:
        spine, across, width, scale = blade_frame(u)
        x = Vector((1.0, 0.0, 0.0))
        ridge = spine + across * (RIDGE * width)
        edge = spine + across * width
        sections.append([spine + x * flat_x(0, width, scale), ridge + x * flat_x(RIDGE * width, width, scale),
                         edge + x * flat_x(width, width, scale), edge - x * flat_x(width, width, scale),
                         ridge - x * flat_x(RIDGE * width, width, scale), spine - x * flat_x(0, width, scale)])
    tip, _, _, _ = blade_frame(1.0)
    # Faces between ring vertices j, j+1: +X flat (dark), +X bevel (bright), edge (bright), -X bevel, -X flat, spine.
    sweep(bm, sections, M_DARK, tip=tip,
          face_materials=[M_DARK, M_EDGE, M_EDGE, M_EDGE, M_DARK, M_DARK])


# ----------------------------------------------------------------------------------------------- runes

def glyph_strokes(ch):
    """Strokes of a glyph in a unit cell (x along the blade toward the tip, y up = toward the spine)."""
    def arc(cx, cy, r, a0, a1, n=14):
        return [(cx + r * math.cos(math.radians(a0 + (a1 - a0) * i / n)),
                 cy + r * math.sin(math.radians(a0 + (a1 - a0) * i / n))) for i in range(n + 1)]
    if ch == "C":
        return [(arc(0.5, 0.5, 0.45, 45, 315), False)]
    if ch == "H":
        return [([(0.12, 0.0), (0.12, 1.0)], False), ([(0.88, 0.0), (0.88, 1.0)], False),
                ([(0.12, 0.5), (0.88, 0.5)], False)]
    if ch == "O":  # a ring with a small ring inside
        return [(arc(0.5, 0.5, 0.46, 0, 360, 20)[:-1], True), (arc(0.5, 0.5, 0.16, 0, 360, 10)[:-1], True)]
    if ch == "I":
        return [([(0.5, 0.0), (0.5, 1.0)], False)]
    raise ValueError(ch)


def build_runes(bm):
    cells = len(RUNE_TEXT)
    pitch = (RUNE_END - RUNE_START) / cells
    for side in (1.0, -1.0):
        # Inlay: a dim glowing strip filling the spine-side band behind the glyphs, half as proud as they are.
        normal = Vector((side, 0.0, 0.0))
        sections = []
        for i in range(13):
            u = RUNE_START - 0.006 + (RUNE_END - RUNE_START + 0.008) * i / 12
            spine, across, width, scale = blade_frame(u)
            band = RIDGE * width
            ring = []
            for b, h in ((0.10, 0.5), (0.90, 0.5), (0.90, -1.0), (0.10, -1.0)):
                bb = band * b
                ring.append(spine + across * bb + normal * (flat_x(bb, width, scale) + RUNE_RAISE * h))
            sections.append(ring if side > 0 else list(reversed(ring)))
        sweep(bm, sections, M_INLAY)
        for c, ch in enumerate(RUNE_TEXT):
            for stroke, closed in glyph_strokes(ch):
                # Seen on its own flat, each side reads left to right: on -X (the reference view, tip to the right)
                # from the guard, on +X (tip to the left) from the tip, with the glyphs mirrored to stay upright.
                ring = []
                cell = c if side < 0 else cells - 1 - c
                for gx, gy in stroke:
                    gx = gx if side < 0 else 1.0 - gx
                    u = RUNE_START + pitch * (cell + 0.5 * (1.0 - RUNE_FILL) + RUNE_FILL * gx)
                    spine, across, width, scale = blade_frame(u)
                    band = RIDGE * width
                    b = band * (0.5 - RUNE_HEIGHT * (gy - 0.5))
                    p = spine + across * b
                    ring.append((p, b, width, scale, across))
                sections = []
                n = len(ring)
                for i, (p, b, width, scale, across) in enumerate(ring):
                    if closed:
                        d = ring[(i + 1) % n][0] - ring[(i - 1) % n][0]
                    else:
                        d = ring[min(n - 1, i + 1)][0] - ring[max(0, i - 1)][0]
                    d.normalize()
                    normal = Vector((side, 0.0, 0.0))
                    perp = normal.cross(d).normalized()
                    surface = p + normal * flat_x(b, width, scale)
                    top, bottom = normal * RUNE_RAISE, normal * (-RUNE_RAISE)
                    sections.append([surface + perp * RUNE_STROKE + top, surface - perp * RUNE_STROKE + top,
                                     surface - perp * RUNE_STROKE + bottom, surface + perp * RUNE_STROKE + bottom])
                sweep(bm, sections, M_RUNE, closed_loop=closed)


# ----------------------------------------------------------------------------------------------- hilt

def build_hilt(bm):
    x, y, z = Vector((1, 0, 0)), Vector((0, 1, 0)), Vector((0, 0, 1))
    # Collar (habaki): a slightly tapered gold sleeve around the blade root.
    w0, t0 = BLADE_WIDTH[0] * 0.5 + 0.004, THICKNESS[1] * 0.5 + 0.0035
    collar = [oval(Vector((0, 0, zz)), t0 * f, w0 * f, x, y) for zz, f in ((0.0, 1.0), (COLLAR_LENGTH, 0.93))]
    sweep(bm, collar, M_GOLD)

    # Guard plate: a lens in the YZ plane, offset toward the spine (where the spike rises).
    spine_half, edge_half = GUARD_SPAN
    lens = []
    for k in range(16):
        a = 2.0 * math.pi * k / 16
        yy = (spine_half if math.sin(a) > 0 else edge_half) * math.sin(a)
        zz = -GUARD_THICKNESS * 0.5 + GUARD_THICKNESS * 0.5 * math.cos(a) * (1.0 + 0.6 * abs(math.sin(a)))
        lens.append(Vector((0.0, yy, zz)))
    sweep(bm, [[p + x * GUARD_DEPTH for p in lens], [p - x * GUARD_DEPTH for p in lens]], M_GOLD)

    # Spine-side spike, leaning toward the blade.
    base = Vector((0.0, spine_half * 0.75, -GUARD_THICKNESS * 0.3))
    tip = Vector((0.0, SPIKE_TIP[0], SPIKE_TIP[1]))
    mid = base.lerp(tip, 0.5) + Vector((0.0, 0.006, -0.006))
    tapered_horn(bm, [bezier(base, mid, tip, i / 10) for i in range(11)], SPIKE_HALF[0], SPIKE_HALF[1], M_GOLD)

    # Back-swept horn on the spine side, curling toward the pommel.
    p0, p1, p2 = (Vector((0.0, py, pz)) for py, pz in HORN)
    tapered_horn(bm, [bezier(p0, p1, p2, i / 12) for i in range(13)], HORN_HALF[0], HORN_HALF[1], M_GOLD)

    # Grip: black oval, swelling slightly in the middle.
    grip = []
    top = -GUARD_THICKNESS
    for i in range(9):
        t = i / 8
        f = (1.0 + (GRIP_SWELL - 1.0) * math.sin(math.pi * t)) * (1.0 + (GRIP_TAPER - 1.0) * t)
        grip.append(oval(Vector((0, -0.002, top - GRIP_LENGTH * t)), GRIP_HALF[0] * f, GRIP_HALF[1] * f, x, y))
    sweep(bm, grip, M_GRIP)

    # Knuckle bow: a flat gold bar from the guard's edge side to the pommel, plus a short spur at the bend.
    (y0, y1), length, half_x = POMMEL
    z0 = top - GRIP_LENGTH + 0.006   # pommel top (it overlaps the grip end a little)
    z1 = z0 - length
    zm = z0 - length * 0.45          # the bow meets the pommel's edge side halfway down
    points = [Vector((0.0, py, pz)) for py, pz in KNUCKLE_BOW]
    points += [Vector((0.0, KNUCKLE_TURN[0], zm + 0.012)), Vector((0.0, KNUCKLE_TURN[1], zm - 0.002)),
               Vector((0.0, KNUCKLE_TURN[2], zm))]
    smooth = []
    for i in range(len(points) - 1):  # Catmull-Rom through the control points
        p0, p1, p2, p3 = points[max(0, i - 1)], points[i], points[i + 1], points[min(len(points) - 1, i + 2)]
        for k in range(6):
            t = k / 6
            smooth.append(0.5 * ((2 * p1) + (-p0 + p2) * t + (2 * p0 - 5 * p1 + 4 * p2 - p3) * t * t
                                 + (-p0 + 3 * p1 - 3 * p2 + p3) * t ** 3))
    smooth.append(points[-1])
    sections = []
    for i, p in enumerate(smooth):
        a = (smooth[min(len(smooth) - 1, i + 1)] - smooth[max(0, i - 1)]).normalized()
        side = Vector((0.0, -a.z, a.y))
        sections.append(oval(p, KNUCKLE_HALF[0], KNUCKLE_HALF[1], x, side, 8))
    sweep(bm, sections, M_GOLD)
    spur_base = Vector((0.0, -0.058, -0.030))
    tapered_horn(bm, [spur_base.lerp(Vector((0.0, -0.074, -0.016)), i / 4) for i in range(5)], 0.005, 0.006, M_GOLD)

    # Pommel cap: a bevelled block at the grip end, with a small hook on the spine side.
    profile = [(y0 + 0.006, z0), (y1 - 0.004, z0), (y1, z0 - 0.006), (y1 + 0.010, z0 + 0.004),
               (y1 + 0.012, z0 - 0.010), (y1, z1 + 0.006), (y1 - 0.006, z1), (y0 + 0.004, z1),
               (y0, z1 + 0.008), (y0, z0 - 0.006)]
    ring = [Vector((0.0, py, pz)) for py, pz in profile]
    sweep(bm, [[p + x * half_x for p in ring], [p - x * half_x for p in ring]], M_GOLD)


# ----------------------------------------------------------------------------------------------- object

def build_sabre():
    bm = bmesh.new()
    build_blade(bm)
    build_runes(bm)
    build_hilt(bm)
    bmesh.ops.translate(bm, verts=bm.verts, vec=Vector((0.0, 0.0, HAND_GAP)))  # origin = the sword hand
    bmesh.ops.triangulate(bm, faces=bm.faces)
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
    mesh = bpy.data.meshes.new("Sabre")
    bm.to_mesh(mesh)
    bm.free()
    for mat in (lit_material("SabreSteel", DARK_STEEL, 0.5, 0.1), lit_material("SabreEdge", BRIGHT_STEEL, 0.2, 0.3),
                emission_material("SabreRune", RUNE_CYAN, 2.0), lit_material("SabreGold", GOLD, 0.35, 0.35),
                lit_material("SabreGrip", GRIP_BLACK, 0.85), emission_material("SabreRuneInlay", RUNE_INLAY, 1.0)):
        mesh.materials.append(mat)
    for poly in mesh.polygons:  # the grip and the bars read better smooth; the blade and the plates stay crisp
        poly.use_smooth = poly.material_index in (M_GRIP,)
    old = bpy.data.objects.get("Sabre")
    if old is not None:
        bpy.data.objects.remove(old)
    obj = bpy.data.objects.new("Sabre", mesh)
    bpy.context.scene.collection.objects.link(obj)
    return obj


def render_preview(path, sabre):
    """Lies the sabre like the reference shot: blade rising to the right, edge down, seen on its -X flat."""
    s, c = math.sin(math.radians(26)), math.cos(math.radians(26))
    # Columns = where the sabre's X, Y, Z axes go. Camera on -X looking +X: screen right = -Y, up = +Z.
    sabre.matrix_world = Matrix(((1, 0, 0, 0), (0, s, -c, 0), (0, c, s, 0), (0, 0, 0, 1)))
    scene = bpy.context.scene
    world = scene.world or bpy.data.worlds.new("World")
    scene.world = world
    world.use_nodes = True
    background = next(n for n in world.node_tree.nodes if n.type == "BACKGROUND")
    background.inputs["Color"].default_value = (0.03, 0.03, 0.03, 1.0)
    background.inputs["Strength"].default_value = 1.0
    light_data = bpy.data.lights.new("PreviewKey", "SUN")
    light_data.energy = 3.0
    light = bpy.data.objects.new("PreviewKey", light_data)
    light.rotation_euler = (math.radians(50), math.radians(-30), math.radians(-60))
    scene.collection.objects.link(light)
    cam_data = bpy.data.cameras.new("PreviewCam")
    cam_data.lens = 70
    cam = bpy.data.objects.new("PreviewCam", cam_data)
    scene.collection.objects.link(cam)
    target = Vector((0.0, -0.20, 0.12))
    cam.location = Vector((-2.8, -0.20, 0.32))
    cam.rotation_euler = (target - cam.location).to_track_quat("-Z", "Y").to_euler()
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
    scene.render.resolution_x = 1280
    scene.render.resolution_y = 672
    scene.render.filepath = path
    bpy.ops.render.render(write_still=True)
    for obj, data, store in ((cam, cam_data, bpy.data.cameras), (light, light_data, bpy.data.lights)):
        bpy.data.objects.remove(obj)
        store.remove(data)
    sabre.matrix_world = Matrix.Identity(4)  # the cook reads the object as it is saved


def main(argv):
    args = argv[argv.index("--") + 1:] if "--" in argv else []
    out = args[args.index("--out") + 1] if "--out" in args else None
    preview = args[args.index("--preview") + 1] if "--preview" in args else None

    if out is not None:  # headless: start from an empty scene
        for obj in list(bpy.data.objects):
            bpy.data.objects.remove(obj)
    sabre = build_sabre()
    print(f"built {sabre.name}: {len(sabre.data.vertices)} verts, {len(sabre.data.polygons)} tris, "
          f"dims {tuple(round(d, 3) for d in sabre.dimensions)}")
    if preview is not None:
        render_preview(preview, sabre)
    if out is not None:
        bpy.ops.wm.save_as_mainfile(filepath=out)
        print(f"saved {out}")


main(sys.argv)
