#!/usr/bin/env python3
"""
MoH Brutal Assault: the 1944 aidman's kit for the treatment animations (cgame cg_cureanim.cpp).

Made here from measurements, nothing downloaded: every mesh is built from its profile or its path in
centimetres, and every texture (labels included) is drawn here. Writes kit_meshes.txt (the meshes) and
kit_*.tga (their textures) next to this file; make_brutalgore_pk3.py packs them.

Mesh file: "mesh <name>", then "part <shader> <polys>", and for each poly a line with its
corner count (3 or 4) and a line a corner of "x y z nx ny nz u v". Units: centimetres. Each mesh's own frame: x along it (its tip +x), z up.
"""
import math, os, random
from PIL import Image, ImageDraw, ImageFont, ImageFilter

HERE = os.path.dirname(os.path.abspath(__file__))

def v_add(a, b): return (a[0] + b[0], a[1] + b[1], a[2] + b[2])
def v_sub(a, b): return (a[0] - b[0], a[1] - b[1], a[2] - b[2])
def v_mul(a, s): return (a[0] * s, a[1] * s, a[2] * s)
def v_dot(a, b): return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]
def v_cross(a, b): return (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])
def v_len(a): return math.sqrt(v_dot(a, a))
def v_norm(a):
    l = v_len(a)
    return (a[0] / l, a[1] / l, a[2] / l) if l > 1e-9 else (0.0, 0.0, 1.0)

class Part:
    def __init__(self, shader):
        self.shader = shader
        self.tris = []   # each: 3 of (pos, normal, uv)

    def quad(self, a, b, c, d):
        self.tris.append((a, b, c, d))   # (kept as a quad: one poly to draw, not two)

    def grid(self, rows, closed_u=False):
        """rows: list (along) of lists (around) of (pos, normal, uv); joined into quads"""
        for i in range(len(rows) - 1):
            r0, r1 = rows[i], rows[i + 1]
            n = len(r0)
            for j in range(n if closed_u else n - 1):
                k = (j + 1) % n
                self.quad(r0[j], r0[k], r1[k], r1[j])

def frames_along(path, up=(0, 0, 1)):
    """a frame (tangent, side, normal) at each point of a path, turned as little as can be"""
    out = []
    n = len(path)
    prev_side = None
    for i in range(n):
        t = v_norm(v_sub(path[min(i + 1, n - 1)], path[max(i - 1, 0)]))
        if prev_side is None:
            side = v_cross(up, t)
            if v_len(side) < 1e-4:
                side = v_cross((1, 0, 0), t)
            side = v_norm(side)
        else:
            side = v_norm(v_sub(prev_side, v_mul(t, v_dot(prev_side, t))))
        nrm = v_cross(t, side)
        out.append((t, side, nrm))
        prev_side = side
    return out

def sweep(part, path, section, segs, up=(0, 0, 1), caps=True, uv_u=1.0):
    """section(i, a) -> (s, n) offsets of the cross-section at point i, angle a (radians), in its side/normal
    plane; it returns a radius-like pair so a rounded rectangle or an ellipse can be made"""
    fr = frames_along(path, up)
    total = sum(v_len(v_sub(path[i + 1], path[i])) for i in range(len(path) - 1)) or 1.0
    run = 0.0
    rows = []
    for i, p in enumerate(path):
        if i:
            run += v_len(v_sub(path[i], path[i - 1]))
        t, side, nrm = fr[i]
        row = []
        for j in range(segs + 1):
            a = 2 * math.pi * j / segs
            (s, q), (ns, nq) = section(i, a)
            pos = v_add(p, v_add(v_mul(side, s), v_mul(nrm, q)))
            nn = v_norm(v_add(v_mul(side, ns), v_mul(nrm, nq)))
            row.append((pos, nn, (run / total * uv_u, j / segs)))
        rows.append(row)
    part.grid(rows)
    if caps:
        for i, sign in ((0, -1), (len(path) - 1, 1)):
            t = fr[i][0]
            c = path[i]
            ring = rows[i]
            for j in range(segs):
                a, b = ring[j], ring[j + 1]
                cn = v_mul(t, sign)
                tri = ((c, cn, (0.5, 0.5)), (a[0], cn, (0.5 + 0.5 * math.cos(2 * math.pi * j / segs), 0.5 + 0.5 * math.sin(2 * math.pi * j / segs))),
                       (b[0], cn, (0.5 + 0.5 * math.cos(2 * math.pi * (j + 1) / segs), 0.5 + 0.5 * math.sin(2 * math.pi * (j + 1) / segs))))
                part.tris.append(tri if sign > 0 else (tri[0], tri[2], tri[1]))

def round_rect(w, h, r):
    """a rounded rectangle's outline, as section(): half-width w, half-height h, corner radius r"""
    r = min(r, w, h)
    def f(i, a):
        c, s = math.cos(a), math.sin(a)
        # a superellipse close to a rounded rectangle, its normal from the gradient
        e = 2 + 8 * (1 - r / max(w, h))
        x = math.copysign(abs(c) ** (2 / e), c) * w
        y = math.copysign(abs(s) ** (2 / e), s) * h
        nx = math.copysign(abs(c) ** (2 - 2 / e), c) / w
        ny = math.copysign(abs(s) ** (2 - 2 / e), s) / h
        return (x, y), (nx, ny)
    return f

def circle(r):
    def f(i, a):
        c, s = math.cos(a), math.sin(a)
        return (c * r(i) if callable(r) else c * r, s * r(i) if callable(r) else s * r), (c, s)
    return f

def lathe(part, profile, segs, axis='x', uv_v=1.0, a0=0.0, a1=2 * math.pi):
    """profile: (along, radius) from one end to the other, turned about the axis (x or z)"""
    # normals from the profile's slope
    pts = profile
    n = len(pts)
    total = sum(math.hypot(pts[i + 1][0] - pts[i][0], pts[i + 1][1] - pts[i][1]) for i in range(n - 1)) or 1.0
    run, rows = 0.0, []
    for i, (z, r) in enumerate(pts):
        if i:
            run += math.hypot(pts[i][0] - pts[i - 1][0], pts[i][1] - pts[i - 1][1])
        za, ra = pts[max(i - 1, 0)]
        zb, rb = pts[min(i + 1, n - 1)]
        dz, dr = zb - za, rb - ra
        nz, nr = -dr, dz
        l = math.hypot(nz, nr) or 1.0
        nz, nr = nz / l, nr / l
        row = []
        for j in range(segs + 1):
            a = a0 + (a1 - a0) * j / segs
            c, s = math.cos(a), math.sin(a)
            if axis == 'x':
                pos = (z, c * r, s * r)
                nn = (nz, c * nr, s * nr)
            else:
                pos = (c * r, s * r, z)
                nn = (c * nr, s * nr, nz)
            row.append((pos, v_norm(nn), (j / segs, run / total * uv_v)))
        rows.append(row)
    part.grid(rows)

def torus(part, centre, R, r, segs=16, rsegs=6, axis=(0, 0, 1)):
    ax = v_norm(axis)
    e1 = v_norm(v_cross(ax, (1, 0, 0) if abs(ax[0]) < 0.9 else (0, 1, 0)))
    e2 = v_cross(ax, e1)
    rows = []
    for i in range(segs + 1):
        a = 2 * math.pi * i / segs
        d = v_add(v_mul(e1, math.cos(a)), v_mul(e2, math.sin(a)))
        row = []
        for j in range(rsegs + 1):
            b = 2 * math.pi * j / rsegs
            nn = v_add(v_mul(d, math.cos(b)), v_mul(ax, math.sin(b)))
            pos = v_add(centre, v_add(v_mul(d, R), v_mul(nn, r)))
            row.append((pos, nn, (i / segs, j / rsegs)))
        rows.append(row)
    part.grid(rows)

def box(part, c, hx, hy, hz, uvscale=1.0):
    X, Y, Z = (hx, 0, 0), (0, hy, 0), (0, 0, hz)
    faces = [((1, 0, 0), Y, Z, hx), ((-1, 0, 0), Z, Y, hx), ((0, 1, 0), Z, X, hy), ((0, -1, 0), X, Z, hy), ((0, 0, 1), X, Y, hz), ((0, 0, -1), Y, X, hz)]
    for n, a, b, d in faces:
        o = v_add(c, v_mul(n, d))
        p = [v_add(o, v_add(v_mul(a, sa), v_mul(b, sb))) for sa, sb in ((-1, -1), (1, -1), (1, 1), (-1, 1))]
        uv = [(0, 0), (uvscale, 0), (uvscale, uvscale), (0, uvscale)]
        part.quad(*[(p[k], n, uv[k]) for k in range(4)])

MESHES = {}

def mesh(name, *parts):
    MESHES[name] = [p for p in parts if p.tris]

# ----------------------------------------------------------------------------- forceps (hemostat), one half
# A 14 cm Kelly-Pean hemostat: finger ring at the back (x 0), shank to the box joint (x 9), jaw to the tip
# (x 14). The two halves cross at the joint: this one's ring is on +y, its jaw on -y of the line. The animation
# turns each half about the joint (z) to open the jaws.
def forceps_half(name, jaw=5.0, jawW=0.24, holder=False):
    steel = Part('kit_steel')
    hinge = 9.0
    # the ring, a little oval, on its side
    torus(steel, (-0.2, 1.25, 0), 0.85, 0.16, 14, 5)
    # the shank: from the ring in to the joint, a flat bar a little bent
    path = []
    for i in range(9):
        f = i / 8
        x = 0.55 + (hinge - 0.55) * f
        y = 1.25 * (1 - f) ** 1.35 + 0.02
        path.append((x, y, 0))
    sweep(steel, path, round_rect(0.2, 0.13, 0.08), 6, caps=True, uv_u=4)
    # the ratchet, near the ring
    for k in range(3):
        box(steel, (1.6 + k * 0.2, 0.84 - k * 0.02, 0.12), 0.06, 0.12, 0.05)
    # the box joint
    box(steel, (hinge, 0.0, 0.0), 0.42, 0.34, 0.15)
    torus(steel, (hinge, 0.0, 0.16), 0.16, 0.05, 8, 3)
    # the jaw: tapered, a little curved (a Kelly's jaws are straight; a Pean's are: leave it straight)
    path = [(hinge + 0.3 + jaw * i / 6, -0.02 - 0.03 * (i / 6), 0) for i in range(7)]
    w0, w1 = (jawW * 1.6, jawW * 1.35) if holder else (jawW, jawW * 0.45)
    sweep(steel, path, lambda i, a, w0=w0, w1=w1: round_rect(w0 + (w1 - w0) * i / 6, 0.11, 0.05)(i, a), 6, caps=True, uv_u=3)
    # the jaw's grip: serrations (the holder: a dark insert)
    grip = Part('kit_insert' if holder else 'kit_steeldark')
    for k in range(int(jaw / 0.6)):
        x = hinge + 0.6 + k * 0.6
        if x > hinge + jaw:
            break
        wk = w0 + (w1 - w0) * (x - hinge - 0.3) / jaw
        grip.quad(((x - 0.12, -wk * 0.8, -0.115), (0, 0, -1), (0, 0)), ((x + 0.12, -wk * 0.8, -0.115), (0, 0, -1), (1, 0)), ((x + 0.12, wk * 0.8, -0.115), (0, 0, -1), (1, 1)), ((x - 0.12, wk * 0.8, -0.115), (0, 0, -1), (0, 1)))
    mesh(name, steel, grip)

forceps_half('forceps', 5.0, 0.24)
forceps_half('holder', 3.2, 0.26, holder=True)

# ----------------------------------------------------------------------------- the curved needle: drawn by code

# ----------------------------------------------------------------------------- morphine syrette
# A collapsible tin tube 1.1 cm across, 4 cm long, crimped flat at the back, a hub, a 2.5 cm needle in its
# glassine cover, the wire loop through the hub that breaks its seal. Tip +x.
def syrette():
    tube = Part('kit_syrette')
    prof = []
    for i in range(14):
        f = i / 13
        x = -4.2 + 3.9 * f
        r = 0.55 * (0.72 + 0.28 * min(1, f * 6)) if f < 0.9 else 0.55 * (1 - (f - 0.9) * 6)
        prof.append((x, max(r, 0.22)))
    prof.append((-0.1, 0.18))
    lathe(tube, prof, 14, 'x', uv_v=1)
    # the crimp: flattened back end
    crimp = Part('kit_syrette')
    box(crimp, (-4.45, 0, 0), 0.3, 0.6, 0.06, 0.2)
    hub = Part('kit_steel')
    lathe(hub, [(-0.15, 0.2), (0.0, 0.2), (0.3, 0.12), (0.35, 0.05)], 10, 'x')
    needle = Part('kit_steel')
    lathe(needle, [(0.3, 0.025), (2.6, 0.025), (2.9, 0.002)], 6, 'x')
    cover = Part('kit_glass')
    lathe(cover, [(0.25, 0.12), (2.2, 0.11), (2.5, 0.04)], 8, 'x')
    wire = Part('kit_steel')
    torus(wire, (0.05, 0, 0.55), 0.4, 0.025, 14, 4, axis=(0, 1, 0))
    mesh('syrette', tube, crimp, hub, needle, cover, wire)

syrette()

# ----------------------------------------------------------------------------- the canteen (M1910, in its cover)
# 17 cm tall, 12.5 wide, 7 deep; the cover's canvas with its flaps; an aluminium neck and black cap with its
# chain. Its mouth +x (held, the code tips it), its flat back -z... here: its height along x, the cap at +x.
def canteen():
    # the body: a flat kidney, its front convex and its back hollowed to sit on the hip; square-ish with rounded
    # corners seen from the front, the shoulders sloping in to the neck
    cover = Part('kit_canteen')
    NS, NA = 12, 20
    X0, X1 = -8.5, 6.6
    rows = []
    for i in range(NS + 1):
        f = i / NS
        x = X0 + (X1 - X0) * f
        # half width and half depth at this height
        rb = min(1.0, (x - X0) / 1.6)            # (the bottom's rounding)
        base = math.sqrt(max(0.0, 1 - (1 - rb) ** 2))
        sh = max(0.0, (x - 2.6) / (X1 - 2.6))     # (the shoulders, into the neck)
        W = 6.25 * (0.25 + 0.75 * base) * (1 - 0.78 * sh ** 1.6)
        D = 3.5 * (0.3 + 0.7 * base) * (1 - 0.6 * sh ** 1.6)
        row = []
        for j in range(NA + 1):
            a = 2 * math.pi * j / NA
            c, s_ = math.cos(a), math.sin(a)
            e = 4.0
            y = math.copysign(abs(c) ** (2 / e), c) * W
            z = math.copysign(abs(s_) ** (2 / e), s_) * D
            z += 0.9 * (1 - (y / max(W, 0.1)) ** 2) - 0.45     # (the kidney's curve)
            ny = math.copysign(abs(c) ** (2 - 2 / e), c) / max(W, 0.1)
            nz = math.copysign(abs(s_) ** (2 - 2 / e), s_) / max(D, 0.1)
            row.append(((x, y, z), v_norm((0, ny, nz)), (j / NA, 1 - f)))
        rows.append(row)
    cover.grid(rows)
    # its bottom closed
    bot = Part('kit_canteen')
    c0 = (X0, 0, 0.45)
    for j in range(NA):
        bot.tris.append(((c0, (-1, 0, 0), (0.5, 1)), (rows[0][j + 1][0], (-1, 0, 0), (0.5, 1)), (rows[0][j][0], (-1, 0, 0), (0.5, 1))))
    # the two flaps folded down over the front of the shoulders, each with its snap
    flap = Part('kit_canteen')
    snap = Part('kit_steeldark')
    for sgn in (1, -1):
        pts = []
        for k in range(5):
            g = k / 4
            x = 2.2 + 3.9 * g
            sh = max(0.0, (x - 2.6) / (X1 - 2.6))
            W = 6.25 * (1 - 0.78 * sh ** 1.6)
            D = 3.5 * (1 - 0.6 * sh ** 1.6)
            pts.append((x, W, D))
        for k in range(4):
            (xa, wa, da), (xb, wb, db) = pts[k], pts[k + 1]
            ya0, ya1 = 0.35 * sgn, (wa - 0.3) * sgn
            yb0, yb1 = 0.35 * sgn, (wb - 0.3) * sgn
            fz = lambda y, w, d: d + 0.9 * (1 - (y / w) ** 2) - 0.45 + 0.18
            q = [((xa, ya0, fz(ya0, wa, da)), (0, 0, 1), (0.05, 0.1)), ((xa, ya1, fz(ya1, wa, da)), (0, 0, 1), (0.3, 0.1)),
                 ((xb, yb1, fz(yb1, wb, db)), (0, 0, 1), (0.3, 0.0)), ((xb, yb0, fz(yb0, wb, db)), (0, 0, 1), (0.05, 0.0))]
            flap.quad(*(q if sgn > 0 else [q[0], q[3], q[2], q[1]]))
        yy = 3.0 * sgn
        zz = 3.5 + 0.9 * (1 - (yy / 6.0) ** 2) - 0.45 + 0.25
        torus(snap, (2.9, yy, zz), 0.3, 0.1, 10, 4)
    neck = Part('kit_alu')
    lathe(neck, [(6.4, 1.5), (7.0, 1.3), (8.1, 1.2), (8.2, 1.0)], 14, 'x')
    cap = Part('kit_cap')
    lathe(cap, [(8.0, 1.25), (8.1, 1.3), (9.4, 1.3), (9.55, 1.1), (9.6, 0.2)], 16, 'x')
    chain = Part('kit_steeldark')
    for k in range(6):
        torus(chain, (8.0 - k * 0.42, 1.55 + 0.1 * k, 0.6 + 0.2 * k), 0.2, 0.05, 8, 3, axis=(0, 1, 0) if k % 2 else (0, 0, 1))
    mesh('canteen', cover, bot, flap, snap, neck, cap, chain)

canteen()

# ----------------------------------------------------------------------------- dried plasma (reconstituted)
# The 400 cc bottle of the Army-Navy plasma package, hung upside down: body 7 cm across, 12 tall, its label,
# the rubber stopper at its mouth (-x: down as it hangs), the wire bail it hangs by at its bottom (+x).
def plasma():
    glass = Part('kit_glass')
    prof = [(-7.4, 0.9), (-6.8, 1.15), (-6.0, 1.2), (-5.2, 2.6), (-4.6, 3.4), (-4.0, 3.55), (5.6, 3.55), (6.1, 3.4), (6.3, 2.8), (6.35, 0.0)]
    lathe(glass, prof, 20, 'x')
    label = Part('kit_plasmalabel')
    lathe(label, [(-2.8, 3.6), (3.6, 3.6)], 20, 'x', a0=-1.3, a1=1.3)
    stopper = Part('kit_rubber')
    lathe(stopper, [(-8.6, 0.0), (-8.6, 0.95), (-7.7, 1.05), (-6.9, 0.95), (-6.9, 0.0)], 14, 'x')
    band = Part('kit_alu')
    lathe(band, [(4.6, 3.62), (5.4, 3.62)], 20, 'x')
    bail = Part('kit_steeldark')
    path = [(5.0, 3.62 * math.cos(a), 0) if False else (5.0 + 2.6 * math.sin(a), 3.62 * math.cos(a), 0) for a in [k / 12 * math.pi for k in range(13)]]
    sweep(bail, path, circle(0.08), 6, caps=False)
    mesh('plasma', glass, label, stopper, band, bail)

plasma()

# the liquid inside, drawn as its own (the level drops)
def plasma_liquid():
    liq = Part('kit_plasma')
    lathe(liq, [(-5.0, 0.0), (-5.0, 2.7), (-4.4, 3.25), (-3.9, 3.35), (5.3, 3.35), (5.5, 0.0)], 18, 'x')
    mesh('plasmaliquid', liq)

plasma_liquid()

# ----------------------------------------------------------------------------- burn ointment: a metal tube
def ointment():
    tube = Part('kit_ointment')
    prof = [(-6.0, 0.05)]
    for i in range(12):
        f = i / 11
        x = -6.0 + 5.2 * f
        prof.append((x, 0.75 * (0.35 + 0.65 * min(1, f * 2.2))))
    prof += [(-0.6, 0.75), (-0.2, 0.42), (0.0, 0.3)]
    lathe(tube, prof, 14, 'x')
    crimp = Part('kit_alu')
    box(crimp, (-6.25, 0, 0), 0.35, 0.95, 0.07, 0.3)
    nozzle = Part('kit_alu')
    lathe(nozzle, [(0.0, 0.3), (0.5, 0.22), (0.6, 0.12), (0.62, 0.0)], 10, 'x')
    mesh('ointment', tube, crimp, nozzle)

ointment()

def ointment_cap():
    cap = Part('kit_cap')
    lathe(cap, [(0.0, 0.0), (0.0, 0.34), (0.05, 0.38), (0.9, 0.38), (0.95, 0.0)], 12, 'x')
    mesh('ointmentcap', cap)

ointment_cap()

# ----------------------------------------------------------------------------- sulfanilamide shaker envelope
# 6 x 9 cm paper packet, its top torn open, a little puffed with the crystals: mouth +x.
def sulfa():
    env = Part('kit_sulfa')
    rows = []
    for i in range(7):
        f = i / 6
        x = -4.5 + 9.0 * f
        row = []
        for j in range(9):
            g = j / 8
            y = -3.0 + 6.0 * g
            puff = 0.35 * math.sin(math.pi * g) * math.sin(math.pi * min(1, f * 1.15))
            row.append(((x, y, puff), (0, 0, 1), (1 - g, 1 - f)))
        rows.append(row)
    env.grid(rows)
    back = Part('kit_paper')
    rows2 = [[((p[0], p[1], -p[2]), (0, 0, -1), uv) for (p, n, uv) in row] for row in rows]
    back.grid([list(reversed(r)) for r in rows2])
    # the torn lip
    lip = Part('kit_paper')
    for j in range(8):
        y0, y1 = -3.0 + 6.0 * j / 8, -3.0 + 6.0 * (j + 1) / 8
        h = 0.25 + 0.2 * random.Random(j).random()
        lip.quad(((4.5, y0, 0.05), (0, 0, 1), (0, 0)), ((4.5, y1, 0.05), (0, 0, 1), (1, 0)), ((4.5 + h, y1, 0.1), (0, 0, 1), (1, 1)), ((4.5 + h, y0, 0.1), (0, 0, 1), (0, 1)))
    mesh('sulfa', env, back, lip)

sulfa()

# ----------------------------------------------------------------------------- iodine swab
# A 10 cm wooden applicator, its cotton tip soaked brown, the crushed glass ampoule's paper sleeve at its back.
def swab():
    stick = Part('kit_wood')
    lathe(stick, [(-9.0, 0.0), (-9.0, 0.14), (0.0, 0.14), (0.0, 0.0)], 6, 'x')
    tip = Part('kit_cotton')
    prof = [(-0.4, 0.15)] + [(0.0 + 1.3 * (i / 8), 0.5 * math.sin(math.pi * (0.15 + 0.85 * i / 8))) for i in range(9)] + [(1.32, 0.0)]
    lathe(tip, prof, 10, 'x')
    sleeve = Part('kit_paper')
    lathe(sleeve, [(-9.2, 0.0), (-9.2, 0.42), (-5.5, 0.42), (-5.4, 0.2)], 10, 'x')
    mesh('swab', stick, tip, sleeve)

swab()

# ----------------------------------------------------------------------------- the field tourniquet's buckle
def buckle():
    m = Part('kit_steeldark')
    path = [(0, -2.0, 0), (0, 2.0, 0), (1.4, 2.0, 0), (1.4, -2.0, 0), (0, -2.0, 0)]
    pts = []
    for i in range(4):
        a, b = path[i], path[i + 1]
        for k in range(4):
            pts.append(v_add(a, v_mul(v_sub(b, a), k / 4)))
    pts.append(path[0])
    sweep(m, pts, circle(0.12), 6, caps=False)
    bar = Part('kit_steeldark')
    sweep(bar, [(0.7, -2.0, 0), (0.7, 2.0, 0)], circle(0.1), 6)
    mesh('buckle', m, bar)

buckle()

def windlass():
    s = Part('kit_wood')
    lathe(s, [(-5.0, 0.0), (-5.0, 0.35), (5.0, 0.35), (5.0, 0.0)], 8, 'x')
    mesh('windlass', s)

windlass()

# ----------------------------------------------------------------------------- writing it
def write_meshes():
    out = []
    for name, parts in MESHES.items():
        out.append('mesh %s' % name)
        for p in parts:
            out.append('part %s %d' % (p.shader, len(p.tris)))
            for tri in p.tris:
                out.append('%d' % len(tri))
                for pos, n, uv in tri:
                    out.append('%.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f' % (pos[0], pos[1], pos[2], n[0], n[1], n[2], uv[0], uv[1]))
    with open(os.path.join(HERE, 'kit_meshes.txt'), 'w') as f:
        f.write('\n'.join(out) + '\n')
    total = {n: sum(len(p.tris) for p in ps) for n, ps in MESHES.items()}
    print('meshes:', total)

# ----------------------------------------------------------------------------- textures
FONT = '/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf'
FONTC = '/usr/share/fonts/truetype/dejavu/DejaVuSansCondensed-Bold.ttf'
SERIF = '/usr/share/fonts/truetype/dejavu/DejaVuSerifCondensed-Bold.ttf'

def font(path, size):
    try:
        return ImageFont.truetype(path, size)
    except OSError:
        return ImageFont.load_default()

def noise_img(w, h, base, amp, seed, scale=1):
    rnd = random.Random(seed)
    img = Image.new('RGB', (w // scale, h // scale))
    px = img.load()
    for y in range(h // scale):
        for x in range(w // scale):
            d = (rnd.random() - 0.5) * amp
            px[x, y] = tuple(max(0, min(255, int(c + d))) for c in base)
    return img.resize((w, h), Image.BILINEAR)

def centred(draw, box, text, fnt, fill):
    x0, y0, x1, y1 = box
    tb = draw.textbbox((0, 0), text, font=fnt)
    draw.text((x0 + (x1 - x0 - (tb[2] - tb[0])) / 2 - tb[0], y0 + (y1 - y0 - (tb[3] - tb[1])) / 2 - tb[1]), text, font=fnt, fill=fill)

def save(img, name, alpha=None):
    img = img.convert('RGBA')
    if alpha is not None:
        img.putalpha(alpha)
    img.save(os.path.join(HERE, name + '.tga'))

def textures():
    # steel: brushed along its length
    img = noise_img(64, 64, (178, 182, 186), 40, 1)
    img = img.filter(ImageFilter.BoxBlur(0)).resize((64, 64))
    st = Image.new('RGB', (64, 64))
    src = img.load(); dst = st.load()
    for y in range(64):
        row = [src[x, y] for x in range(64)]
        for x in range(64):
            a = [row[(x + k) % 64] for k in range(-6, 7)]
            dst[x, y] = tuple(sum(c[i] for c in a) // len(a) for i in range(3))
    save(st, 'kit_steel')
    save(noise_img(32, 32, (88, 90, 94), 30, 2), 'kit_steeldark')
    save(noise_img(32, 32, (150, 120, 60), 30, 3), 'kit_insert')
    save(noise_img(64, 64, (196, 198, 200), 24, 4), 'kit_alu')
    save(noise_img(32, 32, (30, 30, 28), 16, 5), 'kit_cap')
    save(noise_img(32, 32, (104, 40, 30), 22, 6), 'kit_rubber')
    # wood: grain along it
    wd = Image.new('RGB', (64, 32)); p = wd.load(); rnd = random.Random(7)
    lines = [rnd.random() for _ in range(32)]
    for y in range(32):
        for x in range(64):
            g = 0.82 + 0.18 * math.sin(y * 1.9 + lines[y] * 6 + x * 0.05)
            p[x, y] = (int(206 * g), int(176 * g), int(124 * g))
    save(wd, 'kit_wood')
    # cotton soaked in iodine
    save(noise_img(32, 32, (120, 56, 22), 50, 8), 'kit_cotton')
    # paper
    save(noise_img(64, 64, (226, 219, 198), 18, 9), 'kit_paper')
    # the canteen's canvas cover: olive drab, woven, stitched round, "US" stamped
    cv = Image.new('RGB', (256, 256)); p = cv.load(); rnd = random.Random(10)
    for y in range(256):
        for x in range(256):
            weave = 0.92 + 0.08 * ((x + (y // 2) % 2) % 2) * ((y + (x // 2) % 2) % 2)
            n = 0.94 + 0.12 * rnd.random()
            p[x, y] = (int(92 * weave * n), int(88 * weave * n), int(58 * weave * n))
    d = ImageDraw.Draw(cv)
    for yy in (20, 236):
        for x in range(0, 256, 6):
            d.line([(x, yy), (x + 3, yy)], fill=(60, 58, 38), width=2)
    centred(d, (14, 100, 114, 160), 'U.S.', font(SERIF, 34), (44, 42, 30))
    cv = cv.filter(ImageFilter.GaussianBlur(0.6))
    save(cv, 'kit_canteen')
    # glass: pale, half clear
    gl = noise_img(32, 32, (205, 222, 228), 14, 11)
    save(gl, 'kit_glass', Image.new('L', (32, 32), 90))
    save(noise_img(32, 32, (214, 168, 78), 16, 12), 'kit_plasma')
    # the plasma bottle's label
    lb = noise_img(256, 128, (230, 224, 204), 14, 13)
    d = ImageDraw.Draw(lb)
    d.rectangle([4, 4, 251, 123], outline=(40, 40, 40), width=2)
    centred(d, (8, 8, 248, 38), 'NORMAL HUMAN PLASMA', font(FONTC, 20), (28, 28, 28))
    centred(d, (8, 40, 248, 62), 'DRIED   250 cc', font(FONTC, 17), (28, 28, 28))
    centred(d, (8, 66, 248, 86), 'For intravenous use only', font(FONTC, 13), (48, 48, 48))
    centred(d, (8, 92, 248, 116), 'U.S. ARMY - NAVY', font(FONTC, 16), (110, 20, 18))
    save(lb, 'kit_plasmalabel')
    # the syrette's tube: tin, its printed band
    sy = noise_img(128, 64, (186, 184, 178), 20, 14)
    d = ImageDraw.Draw(sy)
    d.rectangle([0, 18, 127, 46], fill=(206, 196, 150))
    centred(d, (0, 18, 128, 32), 'MORPHINE TARTRATE', font(FONTC, 10), (30, 30, 30))
    centred(d, (0, 32, 128, 46), '1/2 GRAIN', font(FONTC, 10), (120, 20, 18))
    sy = sy.transpose(Image.ROTATE_90)
    save(sy, 'kit_syrette')
    # the ointment tube: white enamel, blue print
    om = noise_img(256, 64, (222, 222, 216), 10, 15)
    d = ImageDraw.Draw(om)
    d.rectangle([0, 0, 255, 10], fill=(40, 60, 120)); d.rectangle([0, 54, 255, 63], fill=(40, 60, 120))
    centred(d, (0, 12, 256, 34), 'BURN OINTMENT', font(FONTC, 18), (30, 46, 110))
    centred(d, (0, 34, 256, 52), 'MEDICAL DEPARTMENT  U.S. ARMY', font(FONTC, 11), (30, 46, 110))
    om = om.transpose(Image.ROTATE_90)
    save(om, 'kit_ointment')
    # the sulfa envelope
    sf = noise_img(128, 192, (226, 218, 194), 14, 16)
    d = ImageDraw.Draw(sf)
    d.rectangle([4, 4, 123, 187], outline=(60, 50, 40), width=2)
    centred(d, (6, 14, 122, 40), 'SULFANILAMIDE', font(FONTC, 15), (30, 30, 30))
    centred(d, (6, 40, 122, 60), 'CRYSTALLINE', font(FONTC, 12), (30, 30, 30))
    centred(d, (6, 64, 122, 92), '5 GRAMS', font(FONTC, 20), (120, 20, 18))
    for k, line in enumerate(('Sprinkle contents', 'into the wound', 'then apply', 'first-aid dressing')):
        centred(d, (6, 104 + k * 16, 122, 120 + k * 16), line, font(FONTC, 10), (50, 50, 50))
    save(sf, 'kit_sulfa')
    # gauze and the khaki field dressing
    # gauze: an open weave of soft white threads, the gaps a little darker, not a grid
    gz = Image.new('RGB', (128, 128)); p = gz.load(); rnd = random.Random(17)
    for y in range(128):
        for x in range(128):
            wx = 0.5 + 0.5 * math.cos((x + 0.6 * math.sin(y * 0.21)) * math.pi / 1.5)
            wy = 0.5 + 0.5 * math.cos((y + 0.6 * math.sin(x * 0.17)) * math.pi / 1.5)
            th = max(wx, wy)
            c = 206 + 36 * th
            c = int(c * (0.96 + 0.06 * rnd.random()))
            p[x, y] = (c, c, int(c * 0.965))
    gz = gz.filter(ImageFilter.GaussianBlur(0.5))
    save(gz, 'kit_gauze')
    kd = Image.new('RGB', (128, 128)); p = kd.load(); rnd = random.Random(18)
    for y in range(128):
        for x in range(128):
            th = (x % 3 == 0) or (y % 3 == 0)
            n = 0.92 + 0.1 * rnd.random()
            p[x, y] = (int((150 if th else 138) * n), int((134 if th else 122) * n), int((92 if th else 82) * n))
    save(kd, 'kit_dressing')

if __name__ == '__main__':
    write_meshes()
    textures()
