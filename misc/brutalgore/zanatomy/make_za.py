#!/usr/bin/env python3
# make_za.py -- the bones and the organs inside the bodies, from Z-Anatomy (step two; za_export.py is
# step one): each bone and organ fitted, group by group, into the gore skeleton's rest pose, where
# the old skeleton's same group was, then made fit for the game (outer surface, closed, few
# triangles) by organs_mesh.
#   python3 make_za.py <za_export.py's folder> <old skeleton.obj> <organs_mesh tool> <out folder>
# writes za_skeleton.obj and za_organs.obj (the formats of skeleton.obj and organs.obj, see cg_gore.cpp)
# Z-Anatomy (https://github.com/Z-Anatomy/Models-of-human-anatomy), CC BY-SA 4.0, from BodyParts3D,
# (c) The Database Center for Life Science, CC BY-SA 2.1 Japan. What this makes is CC BY-SA 4.0 too.
import json, os, random, re, struct, subprocess, sys, tempfile
import numpy as np

raw, old_path, tool, out = sys.argv[1:5]
idx = {x['name']: x for x in json.load(open(os.path.join(raw, 'index.json')))}
INCH = 0.0254


def tris(name):
    d = open(os.path.join(raw, idx[name]['file']), 'rb').read()
    return np.frombuffer(d, dtype='<f4').reshape(-1, 3).astype(np.float64)


def have(name):
    return name in idx


# ---------------------------------------------------------------- the old skeleton: its joints and groups
joints, groups, head = {}, {}, []
header_j = []
seg = None
verts = []
for line in open(old_path):
    if line.startswith('#j '):
        header_j.append(line.rstrip('\n'))
        n, xyz = line[3:].split('|')
        joints[n] = np.array([float(q) for q in xyz.split()])
    elif line.startswith('#seg '):
        seg = line[5:].strip()
    elif line.startswith('v '):
        p = np.array([float(q) for q in line.split()[1:4]])
        key = '|'.join(seg.split('|')[:2])
        (head if key == 'head|head' else groups.setdefault(key, [])).append(p)
groups = {k: np.array(v) for k, v in groups.items()}
head = np.array(head)

# ---------------------------------------------------------------- Z-Anatomy's own joints (its bones' ends)
def cen(p):
    return p.mean(axis=0)


def end(p, f, top=True):
    z = p[:, 2]
    t = np.quantile(z, 1 - f) if top else np.quantile(z, f)
    return p[z >= t] if top else p[z <= t]


ZJ = {}
for S, s in (('L', 'l'), ('R', 'r')):
    fe = tris('Femur.' + s)
    t = end(fe, 0.06)
    hd = t[np.abs(t[:, 1]) <= np.median(np.abs(t[:, 1]))]
    ZJ['Bip01 %s Thigh' % S] = cen(hd)
    ZJ['Bip01 %s Calf' % S] = cen(end(fe, 0.04, False))
    ZJ['Bip01 %s Foot' % S] = cen(tris('Talus.' + s))
    ZJ['Bip01 %s Toe0' % S] = cen(np.vstack([tris('Proximal phalanx of %s finger of foot.%s' % (f, s)) for f in ('first', 'second', 'third', 'fourth', 'fifth')]))
    hu = tris('Humerus.' + s)
    ZJ['Bip01 %s UpperArm' % S] = cen(end(hu, 0.05))
    ZJ['Bip01 %s Forearm' % S] = cen(end(hu, 0.04, False))
    ZJ['Bip01 %s Hand' % S] = cen(np.vstack([tris(b + ' bone.' + s) for b in ('Lunate', 'Capitate', 'Scaphoid')]))
    ZJ['Bip01 %s Finger22' % S] = cen(tris('Middle phalanx of third finger of hand.' + s))
ZJ['Bip01 Pelvis'] = (ZJ['Bip01 L Thigh'] + ZJ['Bip01 R Thigh']) / 2
ZJ['Bip01 Neck'] = cen(tris('Vertebra C7'))
ZJ['Bip01 Head'] = cen(tris('Atlas (C1)'))

# ---------------------------------------------------------------- the pieces, group by group
ORD = ['first', 'second', 'third', 'fourth', 'fifth', 'sixth', 'seventh', 'eighth', 'ninth', 'tenth', 'eleventh', 'twelfth']
pieces = []     # (group, kind, name, [Z-Anatomy objects])


def add(group, kind, name, objs):
    objs = [o for o in objs if have(o)]
    if objs:
        pieces.append((group, kind, name, objs))


T = 'Bip01 Pelvis|Bip01 Neck'
for s, side in (('l', 'Left'), ('r', 'Right')):
    for i, o in enumerate(ORD):
        add(T, 'fill', 'Rib%d_%s' % (i + 1, side), ['%s rib.%s' % (o.capitalize(), s), 'Costal cartilage of %s rib.%s' % (o, s)])
    add(T, 'fill', 'HipBone_' + side, ['Hip bone.' + s])
    add(T, 'fill', 'Clavicle_' + side, ['Clavicle.' + s])
    add(T, 'fill', 'Scapula_' + side, ['Scapula.' + s])
add(T, 'fill', 'Sternum', ['Manubrium of sternum', 'Body of sternum', 'Xiphoid process'])
for i in range(1, 13):
    add(T, 'fill', 'ThoracicVertebra%d' % i, ['Vertebra T%d' % i])
for i in range(1, 6):
    add(T, 'fill', 'LumbarVertebra%d' % i, ['Vertebra L%d' % i])
add(T, 'fill', 'Sacrum', ['Sacrum', 'Coccyx'])
N = 'Bip01 Neck|Bip01 Head'
add(N, 'fill', 'Atlas', ['Atlas (C1)'])
add(N, 'fill', 'Axis', ['Axis (C2)'])
for i in range(3, 8):
    add(N, 'fill', 'CervicalVertebra%d' % i, ['Vertebra C%d' % i])
FING = ['first', 'second', 'third', 'fourth', 'fifth']
for S, s, side in (('L', 'l', 'Left'), ('R', 'r', 'Right')):
    add('Bip01 %s UpperArm|Bip01 %s Forearm' % (S, S), 'fill', 'Humerus_' + side, ['Humerus.' + s])
    for b in ('Radius', 'Ulna'):
        add('Bip01 %s Forearm|Bip01 %s Hand' % (S, S), 'fill', b + '_' + side, [b + '.' + s])
    H = 'Bip01 %s Hand|Bip01 %s Finger22' % (S, S)
    for b in ('Scaphoid', 'Lunate', 'Triquetrum', 'Pisiform', 'Trapezium', 'Trapezoid', 'Capitate', 'Hamate'):
        add(H, 'fill', b + '_' + side, [b + ' bone.' + s])
    for i, f in enumerate(FING):
        add(H, 'fill', 'Metacarpal%d_%s' % (i + 1, side), ['%s metacarpal bone.%s' % (f.capitalize(), s)])
        for ph in ('Proximal', 'Middle', 'Distal'):
            add(H, 'fill', '%sPhalanx%d_%s' % (ph, i + 1, side), ['%s phalanx of %s finger of hand.%s' % (ph, f, s)])
    add('Bip01 %s Thigh|Bip01 %s Calf' % (S, S), 'fill', 'Femur_' + side, ['Femur.' + s])
    add('Bip01 %s Thigh|Bip01 %s Calf' % (S, S), 'fill', 'Patella_' + side, ['Patella.' + s])
    for b in ('Tibia', 'Fibula'):
        add('Bip01 %s Calf|Bip01 %s Foot' % (S, S), 'fill', b + '_' + side, [b + '.' + s])
    F = 'Bip01 %s Foot|Bip01 %s Toe0' % (S, S)
    for b, o in (('Talus', 'Talus'), ('Calcaneus', 'Calcaneus'), ('Navicular', 'Navicular bone'), ('Cuboid', 'Cuboid bone'),
                 ('MedialCuneiform', 'Medial cuneiform bone'), ('IntermediateCuneiform', 'Intermediate cuneiform bone'),
                 ('LateralCuneiform', 'Lateral cuneiform bone')):
        add(F, 'fill', b + '_' + side, [o + '.' + s])
    for i, f in enumerate(FING):
        add(F, 'fill', 'Metatarsal%d_%s' % (i + 1, side), ['%s metatarsal bone.%s' % (f.capitalize(), s)])
        for ph in ('Proximal', 'Middle', 'Distal'):
            add(F, 'fill', 'Foot%sPx%d_%s' % (ph, i + 1, side), ['%s phalanx of %s finger of foot.%s' % (ph, f, s)])
SKULL = ['Frontal bone', 'Parietal bone.l', 'Parietal bone.r', 'Occipital bone', 'Temporal bone.l', 'Temporal bone.r',
         'Sphenoid bone', 'Ethmoid bone', 'Zygomatic bone.l', 'Zygomatic bone.r', 'Maxilla.l', 'Maxilla.r',
         'Nasal bone.l', 'Nasal bone.r', 'Palatine bone.l', 'Palatine bone.r', 'Vomer']
TEETH = [n for n in idx if idx[n]['kind'] == 'bone' and re.search(r'incisor|canine|premolar|molar', n)]
add('head|head', 'shell', 'Cranium', SKULL)
add('head|head', 'fill', 'Mandible', ['Mandible'] + TEETH)

# ---------------------------------------------------------------- how each group goes where the old one was
def rot_between(a, b):
    a, b = a / np.linalg.norm(a), b / np.linalg.norm(b)
    v, c = np.cross(a, b), float(np.dot(a, b))
    if np.linalg.norm(v) < 1e-9:
        return np.eye(3)
    k = np.array([[0, -v[2], v[1]], [v[2], 0, -v[0]], [-v[1], v[0], 0]])
    return np.eye(3) + k + k @ k * (1 / (1 + c))


def frame(e):
    e = e / np.linalg.norm(e)
    x = np.array([1.0, 0, 0]) if abs(e[0]) < 0.9 else np.array([0, 0, 1.0])
    u = x - e * np.dot(x, e)
    u /= np.linalg.norm(u)
    return np.array([e, u, np.cross(e, u)])     # rows


def box(p):
    return np.quantile(p, 0.005, axis=0), np.quantile(p, 0.995, axis=0)


fits = {}
chosen = {}
report = []
for g in sorted(set(p[0] for p in pieces)):
    src = np.vstack([tris(o) for gg, k, n, objs in pieces if gg == g for o in objs])
    if g == 'head|head':
        # the whole head, as it is (the game fits it to each head model itself)
        lo_o, hi_o = box(head)
        lo_n, hi_n = box(src)
        sc = (hi_o - lo_o) / (hi_n - lo_n)
        fits[g] = (lambda p, lo_n=lo_n, lo_o=lo_o, sc=sc: (p - lo_n) * sc + lo_o)
        report.append('%-34s scale %s' % (g, np.round(sc, 3)))
        continue
    a, b = g.split('|')
    A, B = joints[a], joints[b]
    za, zb = ZJ[a], ZJ[b]
    R = rot_between(zb - za, B - A)
    Fm = frame(B - A)
    o = (groups[g] - A) @ Fm.T
    lo_o, hi_o = box(o)
    # turned about its own length as the old one lies (a limb in the game's rest pose is not held as
    # one in the anatomy's): the turn with the nearest shape, once each is fitted to the other's box
    rng = np.random.default_rng(1)
    so = o[rng.choice(len(o), min(700, len(o)), replace=False)]
    best = (1e18, 0.0)
    # (the right side as the left, mirrored; the upper arm as the forearm, so the elbow keeps its hinge)
    if ' R ' in g:
        turns = [(360 - chosen[g.replace(' R ', ' L ')]) % 360]
    elif 'UpperArm' in g:
        turns = [chosen[g.replace('UpperArm', 'Forearm').replace('Forearm|Bip01 L Forearm', 'Forearm|Bip01 L Hand')]]
    elif g.split('|')[0] in ('Bip01 Pelvis', 'Bip01 Neck'):
        turns = [0]
    else:
        turns = range(0, 360, 5)
    for deg in turns:
        c, sn = np.cos(np.radians(deg)), np.sin(np.radians(deg))
        Rr = np.array([[1, 0, 0], [0, c, -sn], [0, sn, c]])
        q = (src - za) @ R.T @ Fm.T @ Rr.T
        lo_n, hi_n = box(q)
        q = (q - lo_n) * ((hi_o - lo_o) / (hi_n - lo_n)) + lo_o
        sq = q[rng.choice(len(q), min(1500, len(q)), replace=False)]
        d = ((so[:, None, :] - sq[None, :, :]) ** 2).sum(-1)
        cost = np.sqrt(d.min(1)).mean() + np.sqrt(d.min(0)).mean() + 0.0005 * min(deg, 360 - deg)
        if cost < best[0]:
            best = (cost, deg, Rr)
    Rr = best[2] if len(best) > 2 else np.eye(3)
    chosen[g] = best[1]
    q = (src - za) @ R.T @ Fm.T @ Rr.T     # in the group's frame: along it, forward of it, beside it
    lo_n, hi_n = box(q)
    sc = (hi_o - lo_o) / (hi_n - lo_n)
    fits[g] = (lambda p, za=za, R=R, Fm=Fm, Rr=Rr, lo_n=lo_n, lo_o=lo_o, sc=sc, A=A:
               (((p - za) @ R.T @ Fm.T @ Rr.T - lo_n) * sc + lo_o) @ Fm + A)
    report.append('%-34s turned %3d  scale %s  (old %s new %s)  off %.2f' % (g, best[1], np.round(sc, 3), np.round(hi_o - lo_o, 2), np.round(hi_n - lo_n, 2), best[0]))

# ---------------------------------------------------------------- made fit for the game
def mesh(p, cell, keep, close):
    # (where its surface folds too finely to be taken down so far: a little coarser and more closed)
    for k in range(6):
        v, f = mesh1(p, cell * 1.15 ** k, keep, close + k)
        if len(f) <= keep * 1.5:
            break
    return v, f


def mesh1(p, cell, keep, close):
    with tempfile.TemporaryDirectory() as t:
        a, b = os.path.join(t, 'a.raw'), os.path.join(t, 'b.raw')
        (p * INCH).astype('<f4').tofile(a)
        subprocess.check_call([tool, a, b, '%.5f' % cell, str(keep), str(close)], stdout=subprocess.DEVNULL)
        d = open(b, 'rb').read()
    nv, nt = struct.unpack_from('<2i', d)
    v = np.frombuffer(d, dtype='<f4', count=4 * nv, offset=8).reshape(nv, 4).astype(np.float64)
    f = np.frombuffer(d, dtype='<i4', count=3 * nt, offset=8 + 16 * nv).reshape(nt, 3)
    v[:, :3] /= INCH
    return v, f


def area(p):
    t = p.reshape(-1, 3, 3)
    return 0.5 * np.linalg.norm(np.cross(t[:, 1] - t[:, 0], t[:, 2] - t[:, 0]), axis=1).sum()


BUDGET = 30000
placed = []
for g, kind, name, objs in pieces:
    p = fits[g](np.vstack([tris(o) for o in objs]))
    placed.append((g, kind, name, p, area(p)))
k = BUDGET / sum(max(1.0, x[4]) ** 0.75 for x in placed)
lines = ['# MoH Brutal Assault - the bones inside the bodies (models/brutalgore/za_skeleton.obj)',
         '# Bones from Z-Anatomy (https://github.com/Z-Anatomy/Models-of-human-anatomy, CC BY-SA 4.0),',
         '# itself from BodyParts3D, (c) The Database Center for Life Science, CC BY-SA 2.1 Japan.',
         '# Changed: outer surfaces only, far fewer triangles, scaled and fitted to the player skeleton.',
         '# This file is CC BY-SA 4.0. Made by misc/brutalgore/zanatomy/make_za.py.',
         '# Inches (X forward, Y left, Z up), the player skeleton\'s rest pose. The game fits each group',
         '# to a model\'s own joints:',
         '#   #j <joint>|x y z                 where that joint is here',
         '#   #seg <from>|<to>|<fill or shell> the next object\'s joints ("head": into the head model)',
         '#   #socket x y z                    the middle of his left eye socket, in the head\'s pieces', '']
# the middle of his left eye, in the head's pieces as they are placed
eye = cen(np.vstack([tris(n) for n in ('Posterior segment of eyeball.l', 'Anterior segment of eyeball.l') if have(n)]))
sock = fits['head|head'](eye[None])[0]
lines += header_j + ['#socket %.3f %.3f %.3f' % tuple(sock), '']
base = 1
nverts = ntris = 0
for g, kind, name, p, ar in placed:
    ext = p.max(axis=0) - p.min(axis=0)
    cell = min(0.0012, max(0.0005, np.linalg.norm(ext) * INCH / 150))
    keep = int(max(40, min(3200, k * max(1.0, ar) ** 0.75)))
    if name == 'Cranium':
        keep, cell = 4000, 0.0011
    v, f = mesh(p, cell, keep, 1)
    lines += ['#seg %s|%s' % (g, kind), 'o ' + name]
    lines += ['v %.3f %.3f %.3f' % tuple(q[:3]) for q in v]
    lines += ['f %d %d %d' % tuple(t + base) for t in f]
    base += len(v)
    nverts += len(v)
    ntris += len(f)
open(os.path.join(out, 'za_skeleton.obj'), 'w', newline='\n').write('\n'.join(lines) + '\n')
print('skeleton: %d pieces, %d verts, %d tris; socket %s' % (len(placed), nverts, ntris, np.round(sock, 2)))
print('\n'.join(report))

# ---------------------------------------------------------------- the organs, where the bones round them are
def objs(pat, kinds=('organ', 'vessel', 'lymph', 'nerve'), zlo=-1e9):
    return [n for n in idx if idx[n]['kind'] in kinds and re.search(pat, n) and idx[n]['lo'][2] >= zlo]


BRAIN = objs(r'gyrus|gyri|lobule|White matter of telencephalon|[Vv]ermis|Culmen|Declive|Lingula of cerebellum|Tonsil of cerebellum|'
             r'Flocculus|cerebellar peduncle|^Pons|^Midbrain|^Medulla oblongata|^Thalamus|Insula', ('nerve',), 59.5)
ORGANS = [
    # name, Z-Anatomy objects, group, triangles to keep, cell (m), closing, colour, colour in the folds, mottling
    ('lung_l', ['Superior lobe of left lung', 'Inferior lobe of left lung'], T, 900, 0.0018, 7, (0.80, 0.50, 0.47), (0.42, 0.16, 0.16), 0.22),
    ('lung_r', ['Superior lobe of right lung', 'Middle lobe of right lung', 'Inferior lobe of right lung'], T, 900, 0.0018, 7, (0.80, 0.50, 0.47), (0.42, 0.16, 0.16), 0.22),
    ('heart', ['Right atrium', 'Right ventricle', 'Left atrium', 'Left ventricle'], T, 800, 0.0014, 2, (0.56, 0.12, 0.10), (0.72, 0.50, 0.30), 0.18),
    ('liver', ['Liver'], T, 700, 0.0018, 2, (0.40, 0.10, 0.075), (0.20, 0.04, 0.04), 0.10),
    ('stomach', ['Stomach'], T, 600, 0.0018, 2, (0.80, 0.47, 0.40), (0.46, 0.16, 0.14), 0.16),
    ('spleen', ['Spleen'], T, 260, 0.0018, 2, (0.36, 0.09, 0.13), (0.18, 0.03, 0.06), 0.10),
    ('kidney_l', ['Kidney.l'], T, 260, 0.0016, 6, (0.46, 0.14, 0.10), (0.24, 0.05, 0.04), 0.10),
    ('kidney_r', ['Kidney.r'], T, 260, 0.0016, 6, (0.46, 0.14, 0.10), (0.24, 0.05, 0.04), 0.10),
    ('small_intestine', ['Duodenum', 'Jejunum'], T, 3600, 0.0014, 1, (0.84, 0.50, 0.44), (0.40, 0.10, 0.10), 0.14),
    ('large_intestine', ['Ascending colon', 'Transverse colon', 'Descending colon', 'Sigmoid colon', 'Vermiform appendix'], T, 2200, 0.0016, 1, (0.72, 0.44, 0.35), (0.36, 0.12, 0.10), 0.16),
    ('brain', BRAIN, 'head|head', 2600, 0.0010, 2, (0.86, 0.64, 0.58), (0.44, 0.13, 0.12), 0.10),
    ('testicles', ['Testis.l', 'Testis.r', 'Epididymis.l', 'Epididymis.r'], T, 700, 0.0007, 1, (0.86, 0.68, 0.62), (0.55, 0.20, 0.18), 0.10),
    ('bladder', ['Urinary bladder', 'Prostate', 'Seminal gland.l', 'Seminal gland.r'], T, 700, 0.0009, 1, (0.84, 0.60, 0.42), (0.52, 0.20, 0.16), 0.10),
    ('ducts', ['Ductus deferens.l', 'Ductus deferens.r', 'Urethra'], T, 1600, 0.0008, 1, (0.88, 0.74, 0.62), (0.60, 0.30, 0.24), 0.08),
]
lines = ['# The organs inside the bodies (MoH Brutal Assault), made by misc/brutalgore/zanatomy/make_za.py from',
         '#  Z-Anatomy (https://github.com/Z-Anatomy/Models-of-human-anatomy), CC BY-SA 4.0, itself from',
         '#  BodyParts3D, (c) The Database Center for Life Science, CC BY-SA 2.1 Japan.',
         '# Changed: outer surfaces only, far fewer triangles, coloured, and fitted to the skeleton with the bones round them.',
         '# This file is CC BY-SA 4.0. Inches, X forward, Y left, Z up; v x y z r g b']
base = 1
rnd = random.Random(5)
for name, ob, g, keep, cell, close, colour, fold, mottle in ORGANS:
    ob = [o for o in ob if have(o)]
    v, f = mesh(fits[g](np.vstack([tris(o) for o in ob])), cell, keep, close)
    order = np.sort(v[:, 3])
    lo, hi = order[len(order) // 20], order[len(order) * 19 // 20]
    print('  %-16s %2d parts %5d verts %5d tris  middle %s  size %s' % (name, len(ob), len(v), len(f), np.round((v[:, :3].max(0) + v[:, :3].min(0)) / 2, 1), np.round(v[:, :3].max(0) - v[:, :3].min(0), 1)))
    lines.append('#seg %s|organ %s' % (g, name))
    for x, y, z, kk in v:
        gg = max(0.0, min(1.0, (kk - lo) / max(1e-6, hi - lo))) ** 1.5
        m = 1 + mottle * rnd.uniform(-1, 1)
        rgb = [max(0, min(1, (p + (q - p) * gg) * m)) for p, q in zip(colour, fold)]
        lines.append('v %.3f %.3f %.3f %.2f %.2f %.2f' % (x, y, z, *rgb))
    lines += ['f %d %d %d' % tuple(t + base) for t in f]
    base += len(v)
open(os.path.join(out, 'za_organs.obj'), 'w', newline='\n').write('\n'.join(lines) + '\n')


# ---------------------------------------------------------------- the muscles and the big vessels (stage 2)
# Each group is cut where its bones meet: every triangle goes with the bone it lies nearest (arm, thigh, trunk, neck),
# so a vessel down the thigh bends with the thigh and the same vessel in the groin stays with the pelvis. Each piece
# is then fitted as that bone's group was. A tissue is drawn and named, never voxels of its own (the flesh is still
# the flesh): "#seg <from>|<to>|tissue <vessel or muscle> <name>".
VESSELS = [     # name, pattern (either side's objects of one side are taken by the name's side), artery
    ('aorta', r'^(Aortic arch|Thoracic aorta|Abdominal aorta|Ascending aorta|Brachiocephalic trunk)$', True),
    ('vena_cava', r'^(Superior vena cava|Inferior vena cava.*|Right brachiocephalic vein|Left brachiocephalic vein)$', False),
    ('carotid_%s', r'^((Right|Left) common carotid artery|(Internal|External) carotid artery)$', True),
    ('jugular_%s', r'^((Internal|External|Anterior) jugular vein)$', False),
    ('subclavian_%s', r'^((Right|Left) subclavian (artery|vein)|Axillary (artery|vein))$', None),
    ('brachial_%s', r'^(Brachial (artery|veins)|Deep brachial artery)$', None),
    ('forearm_vessels_%s', r'^(Radial artery|Ulnar artery|Radial veins|Ulnar veins)$', None),
    ('iliac_%s', r'^(Common|External|Internal) iliac (artery|vein)$', None),
    ('femoral_%s', r'^(Femoral (artery|vein)|Deep femoral (artery|vein))$', None),
    ('popliteal_%s', r'^Popliteal (artery|vein)$', None),
    ('shin_vessels_%s', r'^((Anterior|Posterior) tibial (artery|veins)|Fibular (artery|veins))$', None),
]
MUSCLES = [
    ('deltoid_%s', r'part of deltoid muscle|^(Supraspinatus|Infraspinatus|Teres major|Teres minor|Subscapularis) muscle'),
    ('pectoral_%s', r'pectoralis (major|minor) muscle|^Pectoralis minor'),
    ('biceps_%s', r'head of biceps brachii$|^(Brachialis|Coracobrachialis) muscle'),
    ('triceps_%s', r'head of triceps brachii$|^Anconeus muscle'),
    ('forearm_muscles_%s', r'^(Brachioradialis muscle|Extensor carpi radialis (brevis|longus)|Flexor carpi radialis|Palmaris longus muscle|'
                           r'Humeral head of (extensor|flexor) carpi ulnaris|.*head of flexor digitorum superficialis|Flexor digitorum profundus|'
                           r'Extensor digitorum|Flexor pollicis longus|Abductor pollicis longus|Extensor pollicis (brevis|longus)|Supinator|'
                           r'.*head of pronator teres|Pronator quadratus|Extensor indicis|Extensor digiti minimi)$'),
    ('quadriceps_%s', r'^(Rectus femoris|Vastus (lateralis|medialis|intermedius)|Sartorius) muscle$'),
    ('hamstrings_%s', r'head of biceps femoris$|^(Semitendinosus|Semimembranosus) muscle$'),
    ('adductors_%s', r'^(Adductor (brevis|longus|magnus)|Gracilis muscle|Pectineus muscle)$'),
    ('gluteus_%s', r'^Gluteus (maximus|medius|minimus) muscle$'),
    ('hip_flexors_%s', r'^(Psoas major|Iliacus muscle)$'),
    ('calf_%s', r'head of gastrocnemius$|^(Soleus|Plantaris|Popliteus|Tibialis posterior) muscle$|^Flexor (digitorum|hallucis) longus$'),
    ('shin_muscles_%s', r'^(Tibialis anterior muscle|Extensor digitorum longus|Extensor hallucis longus|Fibularis (longus|brevis|tertius) muscle)$'),
    ('abdominals', r'^(Rectus abdominis muscle|External abdominal oblique muscle|Internal abdominal oblique muscle|Transversus abdominis muscle|Pyramidalis muscle)$'),
    ('back_muscles', r'^(Latissimus dorsi muscle|(Ascending|Descending|Transverse) part of trapezius muscle|Rhomboid (major|minor) muscle|'
                     r'Iliocostalis (lumborum|thoracis) muscle|Longissimus thoracis muscle|Spinalis thoracis muscle|Multifidus (lumborum|thoracis) muscle|'
                     r'Quadratus lumborum muscle|Serratus posterior (inferior|superior) muscle|Serratus anterior muscle)$'),
    ('neck_muscles', r'^(Sternocleidomastoid muscle|Scalenus (anterior|medius|posterior) muscle|Splenius (capitis|colli) muscle|Levator scapulae|'
                     r'Semispinalis colli muscle|Longus colli muscle|Longus capitis muscle)$'),
    ('intercostals', r'^(External|Internal|Innermost) intercostal muscles$'),
    ('diaphragm', r'^Diaphragm$'),
]


def side_of(n):
    if re.search(r'\.l$', n) or n.startswith('Left '):
        return 'l'
    if re.search(r'\.r$', n) or n.startswith('Right '):
        return 'r'
    return None


# the bones each piece may follow: (group, from, to, radius in inches, side)
SEGS = [(T, 'Bip01 Pelvis', 'Bip01 Neck', 6.5, None), (N, 'Bip01 Neck', 'Bip01 Head', 2.6, None)]
for S, s in (('L', 'l'), ('R', 'r')):
    for a, b, r in (('UpperArm', 'Forearm', 2.2), ('Forearm', 'Hand', 1.8), ('Hand', 'Finger22', 1.2), ('Thigh', 'Calf', 3.3),
                    ('Calf', 'Foot', 2.4), ('Foot', 'Toe0', 1.5)):
        SEGS.append(('Bip01 %s %s|Bip01 %s %s' % (S, a, S, b), 'Bip01 %s %s' % (S, a), 'Bip01 %s %s' % (S, b), r, s))


def split_by_bone(p, side):
    """p: triangles (n*3 x 3) in Z-Anatomy's space; which SEGS each goes with"""
    c = p.reshape(-1, 3, 3).mean(axis=1)
    best = np.full(len(c), 1e18)
    who = np.zeros(len(c), dtype=int)
    for i, (g, a, b, r, sd) in enumerate(SEGS):
        if sd and side and sd != side:
            continue
        A, B = ZJ[a], ZJ[b]
        e = B - A
        t = ((c - A) @ e) / (e @ e)
        over = np.maximum(0, np.maximum(-t, t - 1)) * np.linalg.norm(e)
        d = np.linalg.norm(c - (A + np.clip(t, 0, 1)[:, None] * e), axis=1)
        score = d - r * np.maximum(0, 1 - over / 2.0)
        take = score < best
        best[take] = score[take]
        who[take] = i
    return who


tissues = []        # (name, kind, artery, group, triangles in Z-Anatomy's space)
used = set()
for kind, table in (('vessel', VESSELS), ('muscle', MUSCLES)):
    for row in table:
        name, pat = row[0], row[1]
        sided = '%s' in name
        for sd in (('l', 'r') if sided else (None,)):
            obs = [n for n in idx if idx[n]['kind'] in ('vessel', 'muscle') and re.search(pat, re.sub(r'\.[lr]$', '', n)) and n not in used]
            if sided:
                obs = [n for n in obs if (side_of(n) or ('l' if idx[n]['lo'][1] + idx[n]['hi'][1] > 0 else 'r')) == sd]
            if not obs:
                print('  (no %s)' % (name % sd if sided else name))
                continue
            used.update(obs)
            nm = name % sd if sided else name
            for art in ((True, False) if kind == 'vessel' else (None,)):
                if kind == 'vessel':
                    fixed = row[2]
                    sel = [n for n in obs if (('artery' in n.lower() or 'aort' in n.lower() or 'trunk' in n.lower()) == art)] if fixed is None else (obs if fixed == art else [])
                else:
                    sel = obs
                if not sel:
                    continue
                p = np.vstack([tris(o) for o in sel])
                who = split_by_bone(p, sd)
                t3 = p.reshape(-1, 3, 3)
                for i in sorted(set(who.tolist())):
                    q = t3[who == i].reshape(-1, 3)
                    if len(q) < 3 * 20:
                        continue
                    tissues.append((nm, kind, art, SEGS[i][0], q, len(sel)))

TBUDGET = {'vessel': 14000, 'muscle': 16000}
lines2 = []
tot = {'vessel': 0, 'muscle': 0}
placed2 = []
for nm, kind, art, g, q, nobj in tissues:
    w = fits[g](q)
    placed2.append((nm, kind, art, g, w, area(w)))
for kind in ('vessel', 'muscle'):
    kk = TBUDGET[kind] / sum(max(1.0, x[5]) ** 0.75 for x in placed2 if x[1] == kind)
    for nm, kd, art, g, w, ar in placed2:
        if kd != kind:
            continue
        keep = int(max(80 if kind == 'vessel' else 40, min(1600, kk * max(1.0, ar) ** 0.75)))
        cell = 0.0006 if kind == 'vessel' else 0.0012
        v, f = mesh(w, cell, keep, 1)
        if not len(f):
            continue
        colour, fold, mottle = (((0.66, 0.07, 0.06), (0.36, 0.02, 0.02), 0.06) if art else ((0.30, 0.09, 0.20), (0.15, 0.03, 0.10), 0.06)) \
            if kind == 'vessel' else ((0.54, 0.12, 0.11), (0.30, 0.05, 0.05), 0.12)
        order = np.sort(v[:, 3])
        lo, hi = order[len(order) // 20], order[len(order) * 19 // 20]
        lines2.append('#seg %s|tissue %s %s' % (g, kind, nm))
        for x, y, z, k4 in v:
            gg = max(0.0, min(1.0, (k4 - lo) / max(1e-6, hi - lo))) ** 1.5
            m = 1 + mottle * rnd.uniform(-1, 1)
            rgb = [max(0, min(1, (p + (qq - p) * gg) * m)) for p, qq in zip(colour, fold)]
            lines2.append('v %.3f %.3f %.3f %.2f %.2f %.2f' % (x, y, z, *rgb))
        lines2 += ['f %d %d %d' % tuple(t + base) for t in f]
        base += len(v)
        tot[kind] += len(f)
        print('  %-8s %-22s %-34s %5d tris' % (kind, nm, g, len(f)))
print('tissues: vessels %d tris, muscles %d tris, %d names' % (tot['vessel'], tot['muscle'], len(set(x[0] for x in tissues))))
lines += ['# The muscles and the big vessels: drawn where a round goes and named, no voxels of their own.'] + lines2
open(os.path.join(out, 'za_organs.obj'), 'w', newline='\n').write('\n'.join(lines) + '\n')
