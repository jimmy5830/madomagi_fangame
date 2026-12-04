"""Procedurally builds Mami's musket into a fresh scene and saves Musket.blend.

One object, `Musket`, kept apart from Mami.blend like the sabre is from Sayaka.blend: it is cooked on its own and
attached in the engine to Socket.Musket in her left hand (Player/mami-tomoe/author_clips.py). Modelled on the
reference (a long white flintlock with dark red inlays and white filigree). Parts, all closed solids:

    stock      : one loft from the butt to the nose cap: deep butt, slender wrist (where her hand closes), the lock
                 block, then the forestock under the barrel. White.
    barrel     : round, on top of the forestock, with a muzzle band, a dark bore and a curled front sight. White.
    inlays     : dark red panels on both sides (a long one along the forestock, one on the lock) with raised white
                 filigree vines and curls; a dark red disc on each side of the butt carrying a white cross pattee and
                 four dots.
    lock       : an orange hammer on top, a glowing orange gem in a white bezel on each lock panel (Emission ->
                 cooked emissive).
    trigger    : a white ring guard under the wrist with a dark red trigger inside.

Run headless (no open scene is touched):
    blender -b --factory-startup --python Tools/Soulgem/Assets/musket/author_musket.py -- \
        --out Tools/Soulgem/Assets/musket/source/Musket.blend [--preview <png>]

Conventions (Blender space, metres, cooked with --pivot object --forward=-Y --scale 1), like Sabre.blend:
    origin = the wrist of the stock where her left hand closes, the barrel points -Y (engine +Z), the sights and the
    hammer are on +Z (engine +Y), the sides face +/-X. The muzzle centre is printed at the end: Client
    MusketGeometry::kMuzzle (engine = (-x, z, -y)) must match it.
Material colours are sRGB hex / 255 (the client uses cooked base colours as-is).
"""

import math
import sys

import bmesh
import bpy
from mathutils import Matrix, Vector

# ----- Layout (metres). u = distance forward of the trigger line (Blender -Y), z = up. -------------------------
GRIP_U, GRIP_Z = -0.045, 0.002   # the wrist centre: the object origin (where the hand closes)

# Stock loft stations: (u, bottom z, top z, half width). Butt -> wrist -> lock -> forestock -> nose cap.
STOCK = [
    (-0.400, -0.135, 0.020, 0.021),
    (-0.385, -0.131, 0.023, 0.022),
    (-0.330, -0.115, 0.027, 0.022),
    (-0.250, -0.092, 0.030, 0.021),
    (-0.160, -0.058, 0.032, 0.019),
    (-0.090, -0.032, 0.031, 0.016),
    (-0.045, -0.027, 0.031, 0.0155),
    (-0.010, -0.027, 0.036, 0.017),
    (0.015, -0.030, 0.046, 0.022),
    (0.165, -0.027, 0.046, 0.022),
    (0.200, -0.020, 0.031, 0.018),
    (0.400, -0.016, 0.031, 0.0165),
    (0.610, -0.012, 0.031, 0.0150),
    (0.660, -0.005, 0.031, 0.0130),
]
SECTION_POINTS = 20
SECTION_POWER = 4.0      # superellipse exponent of the stock cross-section (4 = rounded box)

BARREL_Z = 0.034         # barrel axis height
BARREL_R = 0.0125
BARREL_U = (0.10, 0.72)  # breech (inside the lock block) .. muzzle face
MUZZLE_BAND = (0.698, 0.72, 0.0155)
BORE_R = 0.0068
SIGHT = [(0.700, 0.046), (0.709, 0.060), (0.703, 0.071), (0.690, 0.069), (0.686, 0.062)]  # curled front sight
SIGHT_HALF = (0.0028, 0.0040)
REAR_SIGHT = (0.135, 0.0040, 0.0030, 0.0055)  # u, half length, half width, height above the barrel top
RAMROD = (0.640, 0.705, 0.0048, 0.012)        # u range, radius, axis z (under the barrel, ahead of the nose cap)

HAMMER = [(0.050, 0.044), (0.046, 0.062), (0.036, 0.078), (0.040, 0.090), (0.054, 0.093)]  # (u, z) centre line
HAMMER_HALF = (0.0050, 0.0068)
PAN = (0.062, 0.084, 0.0045, 0.0105)          # u range, half width, height of the frizzen block above the lock
GEM = (0.085, 0.010, 0.0095, 0.0130)          # u, z, gem radius, bezel radius (both sides)

FORE_PANEL = (0.210, 0.605, 0.007, 0.0125)    # u range, centre z, half height (lens), on both sides
LOCK_PANEL = (0.000, 0.178, 0.010, 0.0235)
PANEL_RAISE = 0.0010                          # how far a panel face stands off the stock side
PANEL_SINK = 0.0030                           # how deep it reaches into the stock (closed solid)

VINE_R = 0.00165                              # filigree stroke radius (raised white)
CROSS = (-0.285, -0.048, 0.027)               # butt emblem centre (u, z), disc radius
CROSS_ARM = (0.0035, 0.0105, 0.0225)          # cross pattee arm half width at the centre / at the end, arm length

GUARD = (0.010, -0.046, 0.019, 0.0034)        # trigger ring centre (u, z), major radius, minor radius
TRIGGER = [(0.016, -0.027), (0.014, -0.040), (0.006, -0.051), (-0.002, -0.054)]
TRIGGER_HALF = (0.0024, 0.0030)

RING = 14

WHITE = (0xEC / 255, 0xEE / 255, 0xF4 / 255, 1.0)   # #ECEEF4 body
MAROON = (0x5C / 255, 0x1C / 255, 0x2A / 255, 1.0)  # #5C1C2A inlays
ORANGE = (0xEE / 255, 0x9A / 255, 0x34 / 255, 1.0)  # #EE9A34 hammer, frizzen
GEM_GLOW = (0xFF / 255, 0x8C / 255, 0x2A / 255, 1.0)  # #FF8C2A glowing gem (emissive)
BORE = (0x1A / 255, 0x14 / 255, 0x16 / 255, 1.0)    # #1A1416

M_WHITE, M_MAROON, M_ORANGE, M_GEM, M_BORE = range(5)


# ----------------------------------------------------------------------------------------------- helpers

def P(u, z, x=0.0):
    """Layout (u forward, z up, x side) -> object space around the grip origin."""
    return Vector((x, -(u - GRIP_U), z - GRIP_Z))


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


def skin(bm, rings, mat_index, cap=True):
    """Equal-length vertex rings skinned into a tube, capped at both ends (normals are fixed up at the end)."""
    rows = [[bm.verts.new(p) for p in ring] for ring in rings]
    n = len(rows[0])
    for r0, r1 in zip(rows, rows[1:]):
        for j in range(n):
            bm.faces.new((r0[j], r0[(j + 1) % n], r1[(j + 1) % n], r1[j])).material_index = mat_index
    if cap:
        bm.faces.new(list(reversed(rows[0]))).material_index = mat_index
        bm.faces.new(rows[-1]).material_index = mat_index


def circle(center, radius, axis_a, axis_b, count=RING):
    return [center + axis_a * (radius * math.cos(2 * math.pi * k / count))
            + axis_b * (radius * math.sin(2 * math.pi * k / count)) for k in range(count)]


def tube(bm, points, radius, mat_index, count=8, taper_end=1.0):
    """A round stroke through `points` (object space), radius tapering to radius * taper_end at the last point."""
    rings = []
    n = len(points)
    up = Vector((0.0, 0.0, 1.0))
    for i, p in enumerate(points):
        t = (points[min(n - 1, i + 1)] - points[max(0, i - 1)]).normalized()
        a = t.cross(up if abs(t.dot(up)) < 0.9 else Vector((1.0, 0.0, 0.0))).normalized()
        b = t.cross(a).normalized()
        r = radius * (1.0 + (taper_end - 1.0) * i / max(1, n - 1))
        rings.append(circle(p, r, a, b, count))
    skin(bm, rings, mat_index)


def flat_horn(bm, centre_uz, half_x, half_w, mat_index, tip_scale=0.35, samples=10):
    """A flat curved piece in the side (UZ) plane: centre line through `centre_uz` (Catmull-Rom), X thickness half_x,
    in-plane half width half_w at the start narrowing to tip_scale of it at the end."""
    pts = catmull([Vector((u, z)) for u, z in centre_uz], samples)
    rings = []
    n = len(pts)
    for i, p in enumerate(pts):
        a = pts[min(n - 1, i + 1)] - pts[max(0, i - 1)]
        a.normalize()
        side = Vector((-a.y, a.x))  # in-plane normal
        k = 1.0 + (tip_scale - 1.0) * i / (n - 1)
        w, x = half_w * k, half_x * (0.6 + 0.4 * k)
        rings.append([P(p.x + side.x * sw * w, p.y + side.y * sw * w, sx * x)
                      for sw, sx in ((1, 1), (-1, 1), (-1, -1), (1, -1))])
    skin(bm, rings, mat_index)


def catmull(points, samples):
    """Catmull-Rom through 2D/3D points, `samples` per span, endpoints included."""
    out = []
    pts = [points[0]] + points + [points[-1]]
    for i in range(1, len(pts) - 2):
        p0, p1, p2, p3 = pts[i - 1], pts[i], pts[i + 1], pts[i + 2]
        for s in range(samples):
            t = s / samples
            out.append(0.5 * ((2 * p1) + (-p0 + p2) * t + (2 * p0 - 5 * p1 + 4 * p2 - p3) * t * t
                              + (-p0 + 3 * p1 - 3 * p2 + p3) * t * t * t))
    out.append(points[-1].copy())
    return out


def stock_at(u):
    """(bottom z, top z, half width) of the stock loft at u (linear between stations)."""
    for (u0, b0, t0, w0), (u1, b1, t1, w1) in zip(STOCK, STOCK[1:]):
        if u0 <= u <= u1:
            k = (u - u0) / (u1 - u0)
            return b0 + (b1 - b0) * k, t0 + (t1 - t0) * k, w0 + (w1 - w0) * k
    raise ValueError(f"u {u} outside the stock")


def side_x(u, z):
    """|x| of the stock surface at (u, z): the superellipse section solved for x."""
    bottom, top, half_w = stock_at(u)
    zc, hh = 0.5 * (bottom + top), 0.5 * (top - bottom)
    s = min(1.0, abs(z - zc) / hh)
    return half_w * (1.0 - s ** SECTION_POWER) ** (1.0 / SECTION_POWER)


def superellipse(u, bottom, top, half_w):
    zc, hh = 0.5 * (bottom + top), 0.5 * (top - bottom)
    e = 2.0 / SECTION_POWER
    ring = []
    for k in range(SECTION_POINTS):
        a = 2 * math.pi * k / SECTION_POINTS
        c, s = math.cos(a), math.sin(a)
        ring.append(P(u, zc + hh * math.copysign(abs(s) ** e, s), half_w * math.copysign(abs(c) ** e, c)))
    return ring


def side_plate(bm, outline_uz, mat_index, side, raise_by=PANEL_RAISE, sink=PANEL_SINK):
    """A plate following the stock side `side` (+1 / -1): outline in (u, z), its face raise_by off the surface, its
    back sink into the stock. Closed prism (front + back n-gons, side quads)."""
    front = [bm.verts.new(P(u, z, side * (side_x(u, z) + raise_by))) for u, z in outline_uz]
    back = [bm.verts.new(P(u, z, side * (side_x(u, z) - sink))) for u, z in outline_uz]
    n = len(front)
    bm.faces.new(front).material_index = mat_index
    bm.faces.new(list(reversed(back))).material_index = mat_index
    for j in range(n):
        bm.faces.new((front[j], back[j], back[(j + 1) % n], front[(j + 1) % n])).material_index = mat_index


def lens(u0, u1, zc, half_h, count=28, power=0.55, blunt=0.0):
    """Outline of a long pointed lens from u0 to u1 (pointed front end; `blunt` rounds the rear)."""
    top, bottom = [], []
    for k in range(count + 1):
        t = k / count
        h = half_h * (math.sin(math.pi * t) ** power)
        if t < 0.5 and blunt > 0.0:
            h = max(h, half_h * blunt * math.sqrt(max(0.0, 1.0 - (1.0 - 2 * t) ** 2)))
        u = u0 + (u1 - u0) * t
        top.append((u, zc + h))
        bottom.append((u, zc - h))
    outline = top + list(reversed(bottom[1:-1]))
    return outline


def on_side(u, z, side, lift):
    return P(u, z, side * (side_x(u, z) + lift))


# ----------------------------------------------------------------------------------------------- parts

def build_stock(bm):
    rings = [superellipse(u, b, t, w) for u, b, t, w in STOCK]
    skin(bm, rings, M_WHITE)


def build_barrel(bm):
    x_axis, z_axis = Vector((1.0, 0.0, 0.0)), Vector((0.0, 0.0, 1.0))
    u0, u1 = BARREL_U
    rings = [circle(P(u, BARREL_Z), BARREL_R, x_axis, z_axis, 18) for u in (u0, u1)]
    skin(bm, rings, M_WHITE)
    b0, b1, br = MUZZLE_BAND
    skin(bm, [circle(P(u, BARREL_Z), br, x_axis, z_axis, 18) for u in (b0, b1 + 0.001)], M_WHITE)
    # Dark bore: a short plug standing just proud of the muzzle face.
    skin(bm, [circle(P(u, BARREL_Z), BORE_R, x_axis, z_axis, 12) for u in (b1 - 0.004, b1 + 0.0025)], M_BORE)
    # Curled front sight on the muzzle band, rear sight block over the breech.
    flat_horn(bm, SIGHT, *SIGHT_HALF, M_WHITE, tip_scale=0.45)
    u, half_l, half_w, height = REAR_SIGHT
    top = BARREL_Z + BARREL_R
    skin(bm, [[P(uu, top - 0.004, -half_w), P(uu, top + height, -half_w * 0.6), P(uu, top + height, half_w * 0.6),
               P(uu, top - 0.004, half_w)] for uu in (u - half_l, u + half_l)], M_WHITE)
    r0, r1, rr, rz = RAMROD
    skin(bm, [circle(P(uu, rz), rr, x_axis, z_axis, 10) for uu in (r0, r1)], M_MAROON)


def build_lock(bm):
    flat_horn(bm, HAMMER, *HAMMER_HALF, M_ORANGE, tip_scale=0.7)
    u0, u1, half_w, height = PAN
    base = STOCK[8][2] - 0.003
    skin(bm, [[P(u, base, -half_w), P(u, base + height, -half_w), P(u, base + height, half_w), P(u, base, half_w)]
              for u in (u0, u1)], M_ORANGE)
    gu, gz, gr, bezel = GEM
    for side in (1.0, -1.0):
        surface = side_x(gu, gz) + PANEL_RAISE
        x_out = Vector((side, 0.0, 0.0))
        y_axis, z_axis = Vector((0.0, 1.0, 0.0)), Vector((0.0, 0.0, 1.0))
        centre = P(gu, gz)
        skin(bm, [circle(centre + x_out * (surface - 0.001), bezel, y_axis, z_axis, 20),
                  circle(centre + x_out * (surface + 0.0026), bezel, y_axis, z_axis, 20)], M_WHITE)
        skin(bm, [circle(centre + x_out * (surface + 0.002), gr, y_axis, z_axis, 20),
                  circle(centre + x_out * (surface + 0.0048), gr * 0.8, y_axis, z_axis, 20)], M_GEM)


def build_guard(bm):
    cu, cz, major, minor = GUARD
    count = 24
    rings = []
    for k in range(count + 1):
        a = 2 * math.pi * k / count
        c = Vector((cu + major * math.cos(a), cz + major * math.sin(a)))
        radial = Vector((math.cos(a), 0.0, math.sin(a)))  # (u, -, z) direction in layout space
        ring = []
        for j in range(10):
            b = 2 * math.pi * j / 10
            du, dz = radial.x * math.cos(b) * minor, radial.z * math.cos(b) * minor
            ring.append(P(c.x + du, c.y + dz, minor * math.sin(b)))
        rings.append(ring)
    skin(bm, rings[:-1] + [rings[0]], M_WHITE, cap=False)
    # The closing ring duplicates the first ring's vertices; weld them so the torus is one closed solid.
    flat_horn(bm, TRIGGER, *TRIGGER_HALF, M_MAROON, tip_scale=0.6)


def vine(u0, u1, zc, amp, waves, side, curls):
    """Filigree on a panel: a wave from u0 to u1 and a curl at each of its crests listed in `curls`."""
    strokes = []
    pts = []
    steps = 60
    for k in range(steps + 1):
        u = u0 + (u1 - u0) * k / steps
        z = zc + amp * math.sin(2 * math.pi * waves * (u - u0) / (u1 - u0))
        pts.append((u, z))
    strokes.append(pts)
    for crest in curls:
        u = u0 + (u1 - u0) * (crest + 0.25) / waves
        z = zc + amp * math.sin(2 * math.pi * (crest + 0.25))
        d = 1.0 if math.sin(2 * math.pi * (crest + 0.25)) > 0 else -1.0
        spiral = []
        for k in range(22):
            f = k / 21
            ang = math.pi * 0.5 + f * 1.7 * math.pi
            r = amp * 0.95 * (1.0 - 0.65 * f)
            spiral.append((u + 0.6 * amp + r * math.cos(ang) * 1.3, z - d * (amp * 0.95 - r * math.sin(ang))))
        strokes.append([(u, z)] + spiral)
    return strokes


def build_inlays(bm):
    fu0, fu1, fz, fh = FORE_PANEL
    lu0, lu1, lz, lh = LOCK_PANEL
    cu, cz, cr = CROSS
    for side in (1.0, -1.0):
        side_plate(bm, lens(fu0, fu1, fz, fh, power=0.45), M_MAROON, side)
        side_plate(bm, lens(lu0, lu1, lz, lh, power=0.6, blunt=0.9), M_MAROON, side)
        lift = PANEL_RAISE + 0.0004
        for stroke in vine(fu0 + 0.03, fu1 - 0.05, fz, fh * 0.5, 3.0, side, curls=(0, 1, 2)):
            tube(bm, [on_side(u, z, side, lift) for u, z in stroke], VINE_R, M_WHITE, taper_end=0.5)
        for stroke in vine(lu0 + 0.012, lu0 + 0.06, lz + 0.006, lh * 0.32, 1.0, side, curls=(0,)):
            tube(bm, [on_side(u, z, side, lift) for u, z in stroke], VINE_R, M_WHITE, taper_end=0.5)
        # Butt emblem: dark red disc, white cross pattee and four dots.
        disc = [(cu + cr * math.cos(2 * math.pi * k / 32), cz + cr * math.sin(2 * math.pi * k / 32)) for k in range(32)]
        side_plate(bm, disc, M_MAROON, side)
        w0, w1, length = CROSS_ARM
        for k in range(4):
            a = math.pi * 0.5 * k + math.pi * 0.25 * 0  # arms up/down/fore/aft
            d = Vector((math.cos(a), math.sin(a)))
            n = Vector((-d.y, d.x))
            c = Vector((cu, cz))
            quad = [c + n * w0, c + d * length + n * w1, c + d * length - n * w1, c - n * w0]
            side_plate(bm, [(p.x, p.y) for p in quad], M_WHITE, side, raise_by=PANEL_RAISE + 0.0012,
                       sink=0.0005)
            dot = c + Vector((math.cos(a + math.pi / 4), math.sin(a + math.pi / 4))) * (cr * 0.68)
            side_plate(bm, [(dot.x + 0.0032 * math.cos(2 * math.pi * j / 12), dot.y + 0.0032 * math.sin(2 * math.pi * j / 12))
                            for j in range(12)], M_WHITE, side, raise_by=PANEL_RAISE + 0.0010, sink=0.0005)


def build_musket():
    mesh = bpy.data.meshes.new("Musket")
    obj = bpy.data.objects.new("Musket", mesh)
    bpy.context.scene.collection.objects.link(obj)
    for mat in (lit_material("MusketWhite", WHITE, 0.35),
                lit_material("MusketMaroon", MAROON, 0.45),
                lit_material("MusketOrange", ORANGE, 0.35, 0.3),
                emission_material("MusketGem", GEM_GLOW, 2.0),
                lit_material("MusketBore", BORE, 0.8)):
        mesh.materials.append(mat)
    bm = bmesh.new()
    build_stock(bm)
    build_barrel(bm)
    build_lock(bm)
    build_guard(bm)
    build_inlays(bm)
    bmesh.ops.remove_doubles(bm, verts=bm.verts, dist=1e-6)
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
    bmesh.ops.triangulate(bm, faces=bm.faces)
    bm.to_mesh(mesh)
    bm.free()
    for poly in mesh.polygons:
        poly.use_smooth = False
    return obj


def render_preview(path, musket):
    """Lies the musket like the reference shot: barrel rising to the right, trigger guard down, seen on its -X side
    (camera on -X looking +X: screen right = -Y, the barrel)."""
    musket.matrix_world = Matrix.Rotation(math.radians(-22), 4, "X")
    scene = bpy.context.scene
    world = scene.world or bpy.data.worlds.new("World")
    scene.world = world
    world.use_nodes = True
    background = next(n for n in world.node_tree.nodes if n.type == "BACKGROUND")
    background.inputs["Color"].default_value = (0.03, 0.03, 0.03, 1.0)
    background.inputs["Strength"].default_value = 1.0
    light_data = bpy.data.lights.new("PreviewKey", "SUN")
    light_data.energy = 2.2
    light = bpy.data.objects.new("PreviewKey", light_data)
    light.rotation_euler = (math.radians(55), math.radians(-25), math.radians(-70))
    scene.collection.objects.link(light)
    cam_data = bpy.data.cameras.new("PreviewCam")
    cam_data.lens = 55
    cam = bpy.data.objects.new("PreviewCam", cam_data)
    scene.collection.objects.link(cam)
    target = Vector((0.0, -0.18, 0.06))
    cam.location = Vector((-2.4, -0.18, 0.30))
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
    musket.matrix_world = Matrix.Identity(4)


def main(argv):
    args = argv[argv.index("--") + 1:] if "--" in argv else []
    out = args[args.index("--out") + 1] if "--out" in args else None
    preview = args[args.index("--preview") + 1] if "--preview" in args else None

    if out is not None:  # headless: start from an empty scene
        for obj in list(bpy.data.objects):
            bpy.data.objects.remove(obj)
    musket = build_musket()
    muzzle = P(BARREL_U[1], BARREL_Z)
    print(f"built {musket.name}: {len(musket.data.vertices)} verts, {len(musket.data.polygons)} tris, "
          f"dims {tuple(round(d, 3) for d in musket.dimensions)}")
    print(f"muzzle (Blender) {tuple(round(c, 4) for c in muzzle)} -> engine "
          f"({-muzzle.x:.4f}, {muzzle.z:.4f}, {-muzzle.y:.4f}): MusketGeometry::kMuzzle")
    if preview is not None:
        render_preview(preview, musket)
    if out is not None:
        bpy.ops.wm.save_as_mainfile(filepath=out)
        print(f"saved {out}")


main(sys.argv)
