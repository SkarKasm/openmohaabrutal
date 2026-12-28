#!/usr/bin/env python3
# make_organs.py -- models/brutalgore/organs.obj, the organs Brutal gore puts inside the bodies.
#   python3 make_organs.py <folder with the downloaded models> <organs_mesh program> <organs.obj>
# The folder has the Human Reference Atlas's male organs (.glb) and BodyParts3D's stomach, testes,
# epididymides, bladder, prostate, seminal vesicles, deferent ducts, spleen and kidneys (.obj; the last two only say where the stomach goes). SOURCES.txt says where from.
# They are laid out in the gore skeleton's own space (inches, X forward, Y left, Z up), inside its
# ribs and skull, so they go into a body just as the skeleton does.
import json, os, random, struct, subprocess, sys, tempfile

src, tool, dest = sys.argv[1:4]


def glb(name, want):
    d = open(os.path.join(src, name), 'rb').read()
    n = struct.unpack('<I', d[12:16])[0]
    j, b, out = json.loads(d[20:20 + n]), d[28 + n:], []
    def view(a):
        v = j['bufferViews'][a['bufferView']]
        return v.get('byteOffset', 0) + a.get('byteOffset', 0), v.get('byteStride')
    for x in j['nodes']:
        if 'mesh' not in x or not want(x['name']):
            continue
        for p in j['meshes'][x['mesh']]['primitives']:
            a, i = j['accessors'][p['attributes']['POSITION']], j['accessors'][p['indices']]
            o, st = view(a)
            pos = [struct.unpack_from('<3f', b, o + k * (st or 12)) for k in range(a['count'])]
            o, _ = view(i)
            code = {5121: 'B', 5123: 'H', 5125: 'I'}[i['componentType']]
            out += [pos[k] for k in struct.unpack_from('<%d%s' % (i['count'], code), b, o)]
    return out


def obj(name):
    v, out = [], []
    for l in open(os.path.join(src, name)):
        if l[:2] == 'v ':
            v.append(tuple(float(a) for a in l.split()[1:4]))
        elif l[:2] == 'f ':
            q = [v[int(a.split('/')[0]) - 1] for a in l.split()[1:]]
            for k in range(1, len(q) - 1):
                out += [q[0], q[k], q[k + 1]]
    return out


def box(p):
    return [(min(q[k] for q in p) + max(q[k] for q in p)) / 2 for k in range(3)], [max(q[k] for q in p) - min(q[k] for q in p) for k in range(3)]


def torso(p):       # the atlas: X to his left, Y up, Z forward, metres
    x, y, z = p
    up = 0.627 + (y - 0.37) if y > 0.37 else 0.627 + (y - 0.37) * 0.70     # the chest as it is, the belly down to the hips
    return (0.0275 + z * 0.726, x * 0.86, up)


def head(p):
    x, y, z = p
    return ((z + 0.085) * 1.12 - 0.094, x * 1.12, (y - 0.903) * 1.12 + 1.232)


everything = lambda n: True
lungs = lambda side: lambda n: ('segment' in n and ('_left_' if side == 'L' else '_right_') in n) or ('hilum' in n and n.endswith(side))
spleen = glb('3d-vh-m-spleen.glb', everything)
kl = glb('3d-vh-m-kidney-l.glb', lambda n: 'capsule' in n or 'hilum' in n or 'cortex' in n)
kr = glb('3d-vh-m-kidney-r.glb', lambda n: 'capsule' in n or 'hilum' in n or 'cortex' in n)
# the stomach is another man's (X to his left, Y back, Z up, millimetres): put where his kidneys
# and spleen come to this one's
A = [box(obj('FJ3145.obj'))[0], box(obj('FJ3147.obj'))[0], box(obj('FJ2561.obj'))[0]]
B = [box(kl)[0], box(kr)[0], box(spleen)[0]]
s = 0.001 * 0.92
off = [sum(b[0] - a[0] * s for a, b in zip(A, B)) / 3, sum(b[1] - a[2] * s for a, b in zip(A, B)) / 3, sum(b[2] + a[1] * s for a, b in zip(A, B)) / 3]
stomach = [(p[0] * s + off[0], p[2] * s + off[1], -p[1] * s + off[2]) for p in obj('FJ2564.obj')]
# turned over by that? (X, Z, -Y) is a rotation, so its triangles still face out



def tract(*parts):
    # (the bladder down to the testicles, the same other man's: all moved as one, so they stay joined)
    return [((-p[1] - 152) * 0.00105 + 0.054, (p[0] + 1) * 0.00105, (p[2] - 705) * 0.00105 + 0.241) for f in parts for p in obj(f)]


# name, triangles, where, how many to keep, cell (m), closing, colour, colour in the folds, mottling
ORGANS = [
    ('lung_l', glb('3d-vh-m-lung.glb', lungs('L')), torso, 900, 0.0018, 7, (0.80, 0.50, 0.47), (0.42, 0.16, 0.16), 0.22),
    ('lung_r', glb('3d-vh-m-lung.glb', lungs('R')), torso, 900, 0.0018, 7, (0.80, 0.50, 0.47), (0.42, 0.16, 0.16), 0.22),
    ('heart', glb('3d-vh-m-heart.glb', lambda n: 'atrium' in n or 'ventric' in n), torso, 800, 0.0014, 2, (0.56, 0.12, 0.10), (0.72, 0.50, 0.30), 0.18),
    ('liver', glb('3d-vh-m-liver.glb', lambda n: 'capsule' in n), torso, 700, 0.0018, 2, (0.40, 0.10, 0.075), (0.20, 0.04, 0.04), 0.10),
    ('stomach', stomach, torso, 600, 0.0018, 2, (0.80, 0.47, 0.40), (0.46, 0.16, 0.14), 0.16),
    ('spleen', spleen, torso, 260, 0.0018, 2, (0.36, 0.09, 0.13), (0.18, 0.03, 0.06), 0.10),
    ('kidney_l', kl, torso, 260, 0.0016, 6, (0.46, 0.14, 0.10), (0.24, 0.05, 0.04), 0.10),
    ('kidney_r', kr, torso, 260, 0.0016, 6, (0.46, 0.14, 0.10), (0.24, 0.05, 0.04), 0.10),
    ('small_intestine', glb('3d-vh-m-small-intestine.glb', lambda n: 'ileum' in n or 'jejunum' in n or 'duodenum' in n), torso, 3600, 0.0014, 1, (0.84, 0.50, 0.44), (0.40, 0.10, 0.10), 0.14),
    ('large_intestine', glb('3d-sbu-m-large-intestine.glb', lambda n: 'valve' not in n), torso, 2200, 0.0016, 1, (0.72, 0.44, 0.35), (0.36, 0.12, 0.10), 0.16),
    ('brain', glb('3d-allen-m-brain.glb', everything), head, 2600, 0.0010, 0, (0.86, 0.64, 0.58), (0.44, 0.13, 0.12), 0.10),
    ('testicles', tract('FJ3138.obj', 'FJ3136.obj', 'FJ3142.obj', 'FJ3141.obj'), lambda p: p, 700, 0.0007, 1, (0.86, 0.68, 0.62), (0.55, 0.20, 0.18), 0.10),
    ('bladder', tract('FJ3149.obj', 'FJ3139.obj', 'FJ3137.obj', 'FJ3143.obj'), lambda p: p, 700, 0.0009, 1, (0.84, 0.60, 0.42), (0.52, 0.20, 0.16), 0.10),
    ('ducts', tract('FJ3135.obj', 'FJ3140.obj'), lambda p: p, 1600, 0.0008, 1, (0.88, 0.74, 0.62), (0.60, 0.30, 0.24), 0.08),
]
out = ['# The organs inside the bodies (Brutal gore), made by misc/brutalgore/organs/make_organs.py from:',
       '#  Human Reference Atlas 3D Reference Object Library (HuBMAP), CC BY 4.0, https://humanatlas.io/3d-reference-library',
       '#  the stomach, the bladder and the testicles: BodyParts3D, (c) The Database Center for Life Science licensed under CC Attribution 4.0 International',
       '# Changed: outer surfaces only, far fewer triangles, coloured, and fitted to a skeleton.',
       '# Inches, X forward, Y left, Z up; v x y z r g b']
base = 1
rnd = random.Random(5)
for name, tris, where, keep, cell, close, colour, fold, mottle in ORGANS:
    with tempfile.TemporaryDirectory() as t:
        a, b = os.path.join(t, 'a.raw'), os.path.join(t, 'b.raw')
        open(a, 'wb').write(b''.join(struct.pack('<3f', *where(p)) for p in tris))
        subprocess.check_call([tool, a, b, str(cell), str(keep), str(close)])
        d = open(b, 'rb').read()
    nv, nt = struct.unpack_from('<2i', d)
    v = [struct.unpack_from('<4f', d, 8 + 16 * i) for i in range(nv)]
    f = [struct.unpack_from('<3i', d, 8 + 16 * nv + 12 * i) for i in range(nt)]
    order = sorted(q[3] for q in v)
    lo, hi = order[len(order) // 20], order[len(order) * 19 // 20]
    c, e = box([q[:3] for q in v])
    print('  %-16s %5d verts %5d tris  middle %s  size %s' % (name, nv, nt, [round(q, 3) for q in c], [round(q, 3) for q in e]))
    out.append('#seg %s|organ %s' % ('head|head' if where is head else 'Bip01 Pelvis|Bip01 Neck', name))
    for x, y, z, k in v:
        g = max(0.0, min(1.0, (k - lo) / max(1e-6, hi - lo))) ** 1.5
        m = 1 + mottle * rnd.uniform(-1, 1)
        rgb = [max(0, min(1, (p + (q - p) * g) * m)) for p, q in zip(colour, fold)]
        out.append('v %.3f %.3f %.3f %.2f %.2f %.2f' % (x / 0.0254, y / 0.0254, z / 0.0254, *rgb))
    out += ['f %d %d %d' % (a + base, b + base, c + base) for a, b, c in f]
    base += nv
open(dest, 'w', newline='\n').write('\n'.join(out) + '\n')
