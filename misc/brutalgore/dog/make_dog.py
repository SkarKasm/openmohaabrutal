# The dogs' skeleton and organs (Brutal gore): python make_dog.py dog-skeleton.obj ../organs/organs.obj dog.obj
#
# dog-skeleton.obj is mint.gg's "Dog Skeleton" (CC0): one closed mesh, all its bones grown together. Its left half is cut
# into bones along the creases where they meet, each is moved, turned and stretched to where the game's German shepherd has
# that bone, and the right half is its mirror image. The organs are the soldiers' (organs.obj), a dog's way round and size.
# Written in the shepherd's own space (centimetres, X forward, Y left, Z up) as he stands idle: #j are his joints there.
import sys, math
from collections import defaultdict

SRC, ORGANS, OUT = sys.argv[1:4]
J = {'Bip01 Pelvis': (-44.0, .4, 50.9), 'Bip01 Spine': (-38.0, .3, 50.6), 'Bip01 Spine1': (-24.8, .2, 51.0), 'Bip01 Spine2': (-11.5, .1, 50.2),
     'Bip01 Neck': (0, 0, 56.7), 'Bip01 Neck1': (5.2, .1, 62.3), 'Bip01 Head': (9.3, -.1, 68.8), 'eyes bone': (17.8, -.2, 73.7),
     'Bip01 Tail': (-58.3, .5, 53.6), 'Bip01 Tail2': (-84.6, .7, 43.9),
     'Bip01 L Clavicle': (-.8, 2.4, 56.0), 'Bip01 L UpperArm': (-3.0, 8.6, 54.7), 'Bip01 L Forearm': (-10.2, 7.6, 38.3), 'Bip01 L Hand': (-12.8, 7.6, 13.0), 'Bip01 L Finger0': (-12.6, 6.4, 1.8),
     'Bip01 R Clavicle': (-.9, -2.4, 56.0), 'Bip01 R UpperArm': (-3.2, -8.5, 54.7), 'Bip01 R Forearm': (-10.3, -6.9, 38.4), 'Bip01 R Hand': (-12.6, -5.4, 13.1), 'Bip01 R Finger0': (-12.5, -3.6, 1.9),
     'Bip01 L Thigh': (-43.9, 5.5, 50.9), 'Bip01 L Calf': (-43.8, 8.6, 23.8), 'Bip01 L Foot': (-57.1, 9.7, 14.3), 'Bip01 L Toe0': (-54.1, 12.4, .3),
     'Bip01 R Thigh': (-44.0, -4.8, 50.9), 'Bip01 R Calf': (-43.5, -4.0, 23.6), 'Bip01 R Foot': (-57.3, -3.9, 14.6), 'Bip01 R Toe0': (-54.2, -7.4, .8)}

add = lambda a, b: [a[k] + b[k] for k in range(3)]
sub = lambda a, b: [a[k] - b[k] for k in range(3)]
mul = lambda a, s: [c * s for c in a]
dot = lambda a, b: sum(a[k] * b[k] for k in range(3))
cross = lambda a, b: [a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]]
length = lambda a: math.sqrt(dot(a, a))
norm = lambda a: mul(a, 1 / (length(a) or 1))

def curve(pts, x):          # straight from one point of a table to the next, and on past its ends
    i = 0
    while i + 2 < len(pts) and x > pts[i + 1][0]:
        i += 1
    (a, p), (b, q) = pts[i], pts[i + 1]
    return p + (q - p) * (x - a) / (b - a)

# --- the mesh, its corners joined
W, V, F, ix = {}, [], [], []
for l in open(SRC):
    if l.startswith('v '):
        a, b, c = (float(t) * 100 for t in l.split()[1:4])
        k = (round(c, 2), round(a, 2), round(b, 2))
        if k not in W:
            W[k] = len(V); V.append(list(k))
        ix.append(W[k])
    elif l.startswith('f '):
        q = [ix[int(t.split('/')[0]) - 1] for t in l.split()[1:]]
        for k in range(1, len(q) - 1):
            if len({q[0], q[k], q[k + 1]}) == 3:
                F.append((q[0], q[k], q[k + 1]))
centre = lambda q: [sum(V[a][k] for a in q) / 3 for k in range(3)]
nrm = lambda q: norm(cross(sub(V[q[1]], V[q[0]]), sub(V[q[2]], V[q[0]])))

def parts(fs, crease=None):  # what hangs together, not across an inward crease sharper than that (degrees)
    P = {i: i for i in fs}
    def f(a):
        while P[a] != a:
            P[a] = P[P[a]]; a = P[a]
        return a
    E = defaultdict(list)
    for i in fs:
        q = F[i]
        for a, b in ((0, 1), (1, 2), (2, 0)):
            E[tuple(sorted((q[a], q[b])))].append(i)
    for t in E.values():
        for j in t[1:]:
            if crease and dot(sub(centre(F[j]), centre(F[t[0]])), nrm(F[t[0]])) > 0 and math.degrees(math.acos(max(-1, min(1, dot(nrm(F[t[0]]), nrm(F[j])))))) >= crease:
                continue
            P[f(j)] = f(t[0])
    C = defaultdict(list)
    for i in fs:
        C[f(i)].append(i)
    return sorted(C.values(), key=len, reverse=True)

mean = lambda c, k: sum(centre(F[i])[k] for i in c) / len(c)
P35 = parts(range(len(F)), 35)
fore = next(c for c in P35 if mean(c, 1) > 8 and mean(c, 0) > 10 and max(centre(F[i])[2] for i in c) > 40)
shin = next(c for c in P35 if mean(c, 1) < -8 and mean(c, 0) < -20)       # (that one is his right)
trunk = P35[0]

# --- the left half of the trunk, cut down the middle and mirrored
half, NV = [], list(V)
cutv = {}
def mid(a, b):
    k = (min(a, b), max(a, b))
    if k not in cutv:
        A, B = NV[k[0]], NV[k[1]]; u = A[1] / (A[1] - B[1])
        NV.append([A[0] + u * (B[0] - A[0]), 0.0, A[2] + u * (B[2] - A[2])]); cutv[k] = len(NV) - 1
    return cutv[k]
for v in NV:
    if abs(v[1]) < .02:
        v[1] = 0.0
for i in trunk:
    poly = []
    q = F[i]
    for k in range(3):
        a, b = q[k], q[(k + 1) % 3]
        if NV[a][1] >= 0:
            poly.append(a)
        if NV[a][1] * NV[b][1] < 0:
            poly.append(mid(a, b))
    for k in range(1, len(poly) - 1):
        if any(NV[p][1] > 0 for p in (poly[0], poly[k], poly[k + 1])):
            half.append((poly[0], poly[k], poly[k + 1]))
V = NV
twin = {}
def other(a):
    if V[a][1] == 0:
        return a
    if a not in twin:
        V.append([V[a][0], -V[a][1], V[a][2]]); twin[a] = len(V) - 1
    return twin[a]
whole = half + [(other(a), other(c), other(b)) for a, b, c in half]

# --- which bone each triangle is of
def of_trunk(q):
    x, y, z = centre(q); y = abs(y)
    if z > 71 or (x > 43.5 and z > 57):
        return 'skull'
    if x < -11 - max(0, 38 - z) * .15 and y > 6.3 and z > 10:
        return 'hip_l' if centre(q)[1] > 0 else 'hip_r'
    if x < -18 and y > 6.8 and z < -24:
        return 'other shin'     # (the one not cut off: the good one is mirrored for it)
    if x < -18 and y > 6.8:
        return 'thigh_l' if centre(q)[1] > 0 else 'thigh_r'
    if x < -44:
        return 'tail'
    if x > 24 and z > 47 and y < 6:
        return 'neck'
    return 'trunk'
B = defaultdict(list)
for q in whole:
    B[of_trunk(q)].append(q)
for i in fore:
    z = centre(F[i])[2]
    B['blade_l' if z > 21.5 else 'upper_l' if z > -21.5 else 'fore_l' if z > -73 else 'paw_l'].append(F[i])
for i in shin:
    B['shin_l' if centre(F[i])[2] > -74 else 'foot_l'].append(tuple(other(a) for a in (F[i][0], F[i][2], F[i][1])))

def piece(tris):            # its own vertices, crumbs left out, every hole closed
    P = {}
    def f(a):
        while P[a] != a:
            P[a] = P[P[a]]; a = P[a]
        return a
    for q in tris:
        for a in q:
            P.setdefault(a, a)
        P[f(q[1])] = f(q[0]); P[f(q[2])] = f(q[0])
    n = defaultdict(int)
    for q in tris:
        n[f(q[0])] += 1
    tris = [q for q in tris if n[f(q[0])] >= 40]
    vs = sorted({a for q in tris for a in q}); at = {a: i for i, a in enumerate(vs)}
    v = [list(V[a]) for a in vs]; t = [tuple(at[a] for a in q) for q in tris]
    edge = {(q[k], q[(k + 1) % 3]) for q in t for k in range(3)}
    nxt = defaultdict(list)
    for a, b in edge:
        if (b, a) not in edge:
            nxt[b].append(a)
    while any(nxt.values()):
        s = next(k for k in nxt if nxt[k]); loop = [s]; a = nxt[s].pop()
        while a != s and nxt[a]:
            loop.append(a); a = nxt[a].pop()
        m = [sum(v[p][k] for p in loop) / len(loop) for k in range(3)]
        for _ in range(6):      # (the cut's ragged edge drawn smooth)
            was = [v[p][:] for p in loop]
            for i, p in enumerate(loop):
                v[p] = [(was[i - 1][k] + 2 * was[i][k] + was[(i + 1) % len(loop)][k]) / 4 for k in range(3)]
        v.append(m); c = len(v) - 1
        for k in range(len(loop)):
            t.append((loop[k], loop[(k + 1) % len(loop)], c))
    return v, t

# --- where it all goes
S = .455                    # his size to the mesh's: the front legs, paws and skull are right as they are
LONG = [(-45, -51.0), (-12, -30.5), (36, -.5)]                                   # along the back
TOP = [(-46, 18), (-42, 24), (-38, 29.5), (-34, 34), (-30, 37), (-26, 40.5), (-22, 43), (-18, 44.5), (-14, 46), (-10, 47), (-4, 48), (4, 49), (16, 50), (40, 50)]
BACK = [(-51, 54.5), (-45, 56.5), (-39, 57.7), (-30, 59), (-18, 60), (-12, 61.5), (-6, 63), (0, 63.5)]     # its height on him
def to_trunk(p, wide=.42):
    x = curve(LONG, p[0]); d = (curve(TOP, p[0]) - p[2]) * min(1, curve([(-46, .42), (-30, .55), (-16, .9), (-13, 1), (40, 1)], p[0]))     # (the mesh's rump slopes, his is level)
    return [x, p[1] * (wide if abs(p[1]) > 6 else .47 - (.47 - wide) * abs(p[1]) / 6), curve(BACK, x) - (.5 * min(d, 11) + .77 * max(0, d - 11))]

def rod(a, b, A, B, thick):  # what lies from a to b, now from A to B
    u, U = norm(sub(b, a)), norm(sub(B, A)); s = length(sub(B, A)) / length(sub(b, a))
    c, w = dot(u, U), cross(u, U)
    def f(p):
        q = sub(p, a); t = dot(q, u); r = sub(q, mul(u, t))
        r = add(add(mul(r, c), cross(w, r)), mul(w, dot(w, r) / (1 + c)))        # turned from u to U
        return add(add(A, mul(U, t * s)), mul(r, thick))
    return f

TAIL = [(-44, 10), (-48, 1), (-52, -8), (-56, -19), (-60, -29), (-64, -37.5), (-68, -44), (-72, -49.5), (-76, -54.5)]
HIS = [to_trunk((-44, 0, 10)), (-58.5, .5, 50.6), (-71.1, .7, 46.4), J['Bip01 Tail2'][:], (-94, .5, 49)]
def along(line, s):         # the point that far along it (0 to 1), and which way it goes there
    L = [length(sub(line[i + 1], line[i])) for i in range(len(line) - 1)]; s *= sum(L); i = 0
    while i + 1 < len(L) and s > L[i]:
        s -= L[i]; i += 1
    d = norm(sub(line[i + 1], line[i])); return add(line[i], mul(d, s)), d
def to_tail(p):
    best = (1e9, 0, 0); n = len(TAIL) - 1
    lens = [math.dist(TAIL[i], TAIL[i + 1]) for i in range(n)]; done = 0
    for i in range(n):
        a, b = TAIL[i], TAIL[i + 1]; e = (b[0] - a[0], b[1] - a[1])
        t = ((p[0] - a[0]) * e[0] + (p[2] - a[1]) * e[1]) / (e[0] ** 2 + e[1] ** 2)
        t = max(-1 if i == 0 else 0, min(1, t)); o = (p[0] - a[0] - e[0] * t, p[2] - a[1] - e[1] * t); d = math.hypot(*o)
        if d < best[0]:
            best = (d, (done + lens[i] * t) / sum(lens), (e[0] * o[1] - e[1] * o[0]) / lens[i])
        done += lens[i]
    at, d = along(HIS, best[1])
    return [at[0] - d[2] * best[2] * S, at[1] + p[1] * .5, at[2] + d[0] * best[2] * S]

NECK = rod((27, 0, 47), (38, 0, 71), to_trunk((27, 0, 47)), (8.0, 0, 73.0), .45)
# the head: as wide and as high at each step as there is room for under his skin
SKIN = {x: r for x, *r in [(6, 81, 38, 8.9), (9, 82, 45, 9.0), (12, 82, 56, 8.0), (15, 82, 63.5, 5.8), (18, 78.5, 64, 4.1), (21, 74, 64, 3.2), (24, 72, 65, 3.2), (27, 70.5, 66.5, 2.6)]}
def head_table(vs):
    rough = [[5.0 + (p[0] - 33) * .48, p[1] * .40, 65.5 + (p[2] - 59) * .435] for p in vs]
    T = []
    for x in range(5, 29):
        near = [p for p in rough if abs(p[0] - x) < 1.3]
        if not near:
            continue
        t, b, w = (curve([(k, SKIN[k][i]) for k in sorted(SKIN)], x) for i in range(3))
        lo, hi, y = min(p[2] for p in near), max(p[2] for p in near), max(abs(p[1]) for p in near)
        t, b = min(hi, t - .8), max(lo, b + .8); s = (t - b) / (hi - lo)
        T.append((x, min(1, (w - .7) / y), s, b - lo * s))
    for _ in range(3):      # (evened out: no steps in the bone)
        T = [tuple([T[i][0]] + [(T[max(0, i - 1)][k] + 2 * T[i][k] + T[min(len(T) - 1, i + 1)][k]) / 4 for k in (1, 2, 3)]) for i in range(len(T))]
    def f(p):
        x, y, z = 5.0 + (p[0] - 33) * .48, p[1] * .40, 65.5 + (p[2] - 59) * .435
        x2 = max(5, min(28, x)); w, s, o = (curve([(r[0], r[k]) for r in T], x2) for k in (1, 2, 3))
        return [x, y * w, z * s + o]
    return f

A, H = 'Bip01 L ', 'Bip01 R '
out = []                    # (from, to, kind, vertices, triangles)
def put(name, a, b, f, both=True, kind='fill'):
    v, t = piece(B[name]); w = [f(p) for p in v]
    out.append((a, b, kind, w, t))
    if both:                # its mirror image, hung on the right leg as that stands
        m = [[p[0], -p[1], p[2]] for p in w]
        ra, rb = a.replace(A, H), b.replace(A, H); s, e = [J[a][0], -J[a][1], J[a][2]], [J[b][0], -J[b][1], J[b][2]]
        g = rod(s, e, J[ra], J[rb], 1)
        out.append((ra, rb, 'fill', [g(p) for p in m], [(q[0], q[2], q[1]) for q in t]))

put('trunk', 'Bip01 Pelvis', 'Bip01 Neck', to_trunk, False)
put('neck', 'Bip01 Neck', 'Bip01 Head', NECK, False)
put('tail', 'Bip01 Tail', 'Bip01 Tail2', to_tail, False)
for s in 'lr':
    sg = 1 if s == 'l' else -1
    put('hip_' + s, 'Bip01 Pelvis', 'Bip01 Spine', lambda p: [-43 + (p[0] + 25) * .44, sg * (5.6 + (abs(p[1]) - 15) * .30 - max(0, p[2] - 24) * .07), 52.6 + (p[2] - 27) * .33], False)
# (his lower jaw is one with the skull in the mesh: cut off through the gap between his teeth, and up behind the
# last of them to its joint. It is placed with the skull, and hangs on his jaw's bone: cg_gore.cpp SkelDog)
HEAD = head_table(piece(B['skull'])[0])
MOUTH = [(11.4, 70.6), (13, 71.6), (15.8, 71.6), (17.7, 69.5), (19, 69.1), (21, 68.6), (23, 68.15), (25, 68.35), (28, 68.5)]
def of_jaw(q):
    x, y, z = HEAD(centre(q))
    return x > 11.4 and z < curve(MOUTH, min(x, 28))
B['jaw'] = [q for q in B['skull'] if of_jaw(q)]
B['skull'] = [q for q in B['skull'] if not of_jaw(q)]
put('skull', 'Bip01 Head', 'eyes bone', HEAD, False)
CHIN = [(16, 66.6), (18, 65.7), (20, 65.3), (22, 65.3), (24, 65.8), (26, 66.6), (27, 67.2)]
def jaw(p):                 # (lower in front: his lip is no higher, with his mouth open it stood out of it)
    x, y, z = HEAD(p); b = curve(CHIN, max(16, min(27, x)))
    return [x, y, b + (z - b) * (1 - .45 * max(0, min(1, (x - 16) / 5))) if z > b else z]
put('jaw', 'Bip01 Head', 'eyes bone', jaw, False, 'jaw')
put('blade_l', A + 'Clavicle', A + 'UpperArm', rod((30, 17, 22), (24, 12, 49), (-2.5, 7.3, 51.5), (-6.5, 4.6, 64.0), .42))
put('upper_l', A + 'UpperArm', A + 'Forearm', rod((35, 21, 22), (34.5, 21, -21.5), (-2.6, 7.4, 53.2), J[A + 'Forearm'], .42))
put('fore_l', A + 'Forearm', A + 'Hand', rod((34.5, 21, -21.5), (35, 21.5, -73), J[A + 'Forearm'], J[A + 'Hand'], .42))
put('paw_l', A + 'Hand', A + 'Finger0', lambda p: [-12.9 + (p[0] - 36) * .27, 7.6 + (p[1] - 21.5) * .30 + (p[2] + 73) * .02, 1.0 + (p[2] + 95.5) * .53])
put('thigh_l', A + 'Thigh', A + 'Calf', rod((-26, 17, 13), (-31, 20.5, -24), (-43.5, 6.6, 48.5), J[A + 'Calf'], .46))
put('shin_l', A + 'Calf', A + 'Foot', rod((-31, 20.5, -24), (-53, 21, -74), J[A + 'Calf'], J[A + 'Foot'], .42))
put('foot_l', A + 'Foot', A + 'Toe0', lambda p: [-57.0 + (p[0] + 52) * .27 + max(0, p[2] + 80) * .1, 9.9 + (p[1] - 20.5) * .28 - (p[2] + 74) * .10, 1.0 + (p[2] + 95.5) * .62])

# --- the organs: a man's stand up in him, a dog's lie along him (his up is the dog's forward, his front the dog's down)
seg, verts, name = None, [], None
O = {}
for l in open(ORGANS):
    if l.startswith('#seg'):
        name = l.strip().split('organ ')[1]; O[name] = ([], [], len(verts))
    elif l.startswith('v '):
        q = [float(t) for t in l.split()[1:7]]; verts.append(q); O[name][0].append(([q[2], q[1], -q[0]], q[3:6]))
    elif l.startswith('f '):
        O[name][1].append(tuple(int(t) - 1 - O[name][2] for t in l.split()[1:4]))
ROOM = {'lung_l': ((-25.5, -6), (.7, 6.0), (38.5, 55)), 'lung_r': ((-25.5, -6), (-6.0, -.7), (38.5, 55)), 'heart': ((-17.5, -9), (-2.6, 3.0), (34.5, 42.5)),
        'liver': ((-29, -23), (-5.6, 5.6), (35, 48)), 'stomach': ((-34, -28), (-1, 6), (38.5, 48)), 'spleen': ((-37, -32), (4.0, 6.0), (39.5, 47.5)),
        'kidney_l': ((-36.5, -31), (2.2, 5.0), (49.5, 53)), 'kidney_r': ((-34.5, -29), (-5.0, -2.2), (49.5, 53)),
        'small_intestine': ((-41, -31), (-5.2, 5.2), (39, 47)), 'large_intestine': ((-44, -33), (-4.2, 4.2), (44.5, 51)), 'brain': ((8, 14), (-2.6, 2.6), (74.2, 79.6))}
box = lambda names: [(min(p[0][k] for n in names for p in O[n][0]), max(p[0][k] for n in names for p in O[n][0])) for k in range(3)]
def fit(v, frm, to):
    return [[to[k][0] + (p[k] - frm[k][0]) * (to[k][1] - to[k][0]) / (frm[k][1] - frm[k][0]) for k in range(3)] for p, c in v]
for n in O:
    v, t, _ = O[n]
    # (the bladder, the testicles behind and under it, between his hind legs, and what joins them: together)
    w = fit(v, box([n]), ROOM[n]) if n in ROOM else fit(v, box(['bladder', 'testicles', 'ducts']), ((-50.6, -40.5), (-2.9, 2.9), (43.0, 51)))
    if n == 'testicles':    # (in proportion to the bladder they would be a puppy's)
        m = [(a + b) / 2 for a, b in (( min(p[k] for p in w), max(p[k] for p in w)) for k in range(3))]
        w = [[m[0] + (p[0] - m[0]) * 1.5 + .3, m[1] + (p[1] - m[1]) * 1.6, m[2] + (p[2] - m[2]) * 1.5 + .5] for p in w]
    out.append(('Bip01 Head', 'eyes bone', 'organ ' + n, [p + c[1] for p, c in zip(w, v)], t) if n == 'brain' else ('Bip01 Pelvis', 'Bip01 Neck', 'organ ' + n, [p + c[1] for p, c in zip(w, v)], t))

with open(OUT, 'w', newline='\r\n') as f:
    f.write("# The dogs' skeleton and organs (Brutal gore), made by misc/brutalgore/dog/make_dog.py: see SOURCES.txt\n# Centimetres, X forward, Y left, Z up\n")
    for k, p in J.items():
        f.write('#j %s|%g %g %g\n' % ((k,) + tuple(p)))
    base = 1
    for a, b, kind, v, t in out:
        f.write('#seg %s|%s|%s\n' % (a, b, kind))
        for p in v:
            f.write('v ' + ' '.join('%.2f' % c for c in p) + '\n')
        for q in t:
            f.write('f %d %d %d\n' % tuple(i + base for i in q))
        base += len(v)
        print('%-17s %-17s %-22s %5d verts %5d tris' % (a, b, kind, len(v), len(t)), ' '.join('%.0f..%.0f' % (min(p[k] for p in v), max(p[k] for p in v)) for k in range(3)))
