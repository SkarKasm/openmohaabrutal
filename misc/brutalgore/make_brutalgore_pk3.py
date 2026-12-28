#!/usr/bin/env python3
# make_brutalgore_pk3.py -- builds zz_brutalgore.pk3 (the shaders and the few textures Brutal gore
# needs) into the folder given, default the current one. The textures are drawn here, so the pk3
# holds no game art:
#   python3 misc/brutalgore/make_brutalgore_pk3.py <output folder>
# It goes in the game's main folder beside the game's own pak files.
import math
import os
import random
import struct
import sys
import zipfile

HERE = os.path.dirname(os.path.abspath(__file__))


def tga(w, h, pixels):
    # uncompressed 32 bit, origin bottom left
    head = struct.pack('<BBBHHBHHHHBB', 0, 0, 2, 0, 0, 0, 0, 0, w, h, 32, 8)
    body = bytearray()
    for y in range(h):
        for x in range(w):
            r, g, b, a = pixels[(h - 1 - y) * w + x]
            body += bytes((b, g, r, a))
    return head + bytes(body)


def blood_drop(size=64, seed=7):
    # a white blot (the mark's colour tints it) with a ragged edge and a few spatters round it
    rnd = random.Random(seed)
    lobes = [(rnd.uniform(0, 2 * math.pi), rnd.uniform(0.05, 0.14), rnd.randint(3, 7)) for _ in range(4)]
    spots = [(rnd.uniform(-0.8, 0.8), rnd.uniform(-0.8, 0.8), rnd.uniform(0.03, 0.08)) for _ in range(7)]
    px = []
    for y in range(size):
        for x in range(size):
            u = (x + 0.5) / size * 2 - 1
            v = (y + 0.5) / size * 2 - 1
            r = math.hypot(u, v)
            ang = math.atan2(v, u)
            edge = 0.55 + sum(a * math.sin(n * ang + p) for p, a, n in lobes)
            a = max(0.0, min(1.0, (edge - r) / 0.08))
            for sx, sy, sr in spots:
                d = math.hypot(u - sx, v - sy)
                a = max(a, max(0.0, min(1.0, (sr - d) / 0.02)))
            if r > 0.98:
                a = 0.0
            px.append((255, 255, 255, int(a * 255)))
    return tga(size, size, px)


def blood_pool(size=64, seed=11):
    # a soft white pool with an uneven edge, solid in the middle (a run's ribbon takes its middle
    # across the width; a pool mark all of it)
    rnd = random.Random(seed)
    lobes = [(rnd.uniform(0, 2 * math.pi), rnd.uniform(0.03, 0.08), rnd.randint(2, 6)) for _ in range(5)]
    px = []
    for y in range(size):
        for x in range(size):
            u = (x + 0.5) / size * 2 - 1
            v = (y + 0.5) / size * 2 - 1
            r = math.hypot(u, v)
            ang = math.atan2(v, u)
            edge = 0.78 + sum(a * math.sin(n * ang + p) for p, a, n in lobes)
            a = max(0.0, min(1.0, (edge - r) / 0.18))
            if r > 0.99:
                a = 0.0
            px.append((255, 255, 255, int(a * 255)))
    return tga(size, size, px)


def blood_mist(size=128, seed=23):
    # a white wisp of fine spray: soft all round, uneven, no edge and nothing drawn in it, as
    # several small ones over each other make the puff (cg_brutalblood.cpp BB_Spray)
    rnd = random.Random(seed)
    grids = [(n, [[rnd.random() for _ in range(n + 1)] for _ in range(n + 1)]) for n in (4, 8, 16)]

    def noise(x, y):
        total = 0.0
        for (n, g), w in zip(grids, (0.5, 0.32, 0.18)):
            fx, fy = x * n, y * n
            i, j = min(int(fx), n - 1), min(int(fy), n - 1)
            fx, fy = fx - i, fy - j
            fx, fy = fx * fx * (3 - 2 * fx), fy * fy * (3 - 2 * fy)
            total += w * ((g[j][i] * (1 - fx) + g[j][i + 1] * fx) * (1 - fy) + (g[j + 1][i] * (1 - fx) + g[j + 1][i + 1] * fx) * fy)
        return total

    px = []
    for y in range(size):
        for x in range(size):
            u = (x + 0.5) / size * 2 - 1
            v = (y + 0.5) / size * 2 - 1
            r = math.hypot(u, v) + 0.9 * (noise(u * 0.5 + 0.5, v * 0.5 + 0.5) - 0.5)
            t = max(0.0, min(1.0, 1.0 - r / 0.85)) * max(0.0, min(1.0, (0.98 - math.hypot(u, v)) / 0.25))
            px.append((255, 255, 255, int(t * t * (3 - 2 * t) * 255)))
    return tga(size, size, px)


def main():
    out = sys.argv[1] if len(sys.argv) > 1 else '.'
    os.makedirs(out, exist_ok=True)
    path = os.path.join(out, 'zz_brutalgore.pk3')
    with zipfile.ZipFile(path, 'w', zipfile.ZIP_DEFLATED) as z:
        with open(os.path.join(HERE, 'brutalgore.shader'), 'rb') as f:
            z.writestr('scripts/brutalgore.shader', f.read())
        z.writestr('textures/brutalgore/blooddrop.tga', blood_drop())
        z.writestr('textures/brutalgore/bloodpool.tga', blood_pool())
        z.writestr('textures/brutalgore/bloodmist.tga', blood_mist())
        # the prone animations' skeleton (names the stock files only)
        with open(os.path.join(HERE, 'models', 'prone_donor.tik'), 'rb') as f:
            z.writestr('models/brutalgore/prone_donor.tik', f.read())
        # the neck wound's gurgles (CC0, sounds/SOURCES.txt)
        for name in sorted(os.listdir(os.path.join(HERE, 'sounds'))):
            with open(os.path.join(HERE, 'sounds', name), 'rb') as f:
                z.writestr('sound/brutalgore/' + name, f.read())
        for name in ('organs.obj', 'SOURCES.txt'):      # what is inside the bodies (organs/make_organs.py)
            with open(os.path.join(HERE, 'organs', name), 'rb') as f:
                z.writestr('models/brutalgore/' + name, f.read())
    print(path)


if __name__ == '__main__':
    main()
