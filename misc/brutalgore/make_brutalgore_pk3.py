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
    # a white burst of spray: torn in the middle (noise eats holes in it), thrown out in tapering
    # streaks with a drop at the end of each, and drops all round it
    rnd = random.Random(seed)
    grids = [(n, [[rnd.random() for _ in range(n + 1)] for _ in range(n + 1)]) for n in (5, 11, 23)]

    def noise(x, y):
        total = 0.0
        for (n, g), w in zip(grids, (0.5, 0.3, 0.2)):
            fx, fy = x * n, y * n
            i, j = min(int(fx), n - 1), min(int(fy), n - 1)
            fx, fy = fx - i, fy - j
            fx, fy = fx * fx * (3 - 2 * fx), fy * fy * (3 - 2 * fy)
            total += w * ((g[j][i] * (1 - fx) + g[j][i + 1] * fx) * (1 - fy) + (g[j + 1][i] * (1 - fx) + g[j + 1][i + 1] * fx) * fy)
        return total

    streaks, drops = [], []
    for _ in range(34):
        a, reach, wide = rnd.uniform(0, 2 * math.pi), rnd.uniform(0.5, 0.93), rnd.uniform(0.022, 0.055)
        streaks.append((math.cos(a), math.sin(a), reach, wide))
        drops.append((math.cos(a) * reach, math.sin(a) * reach, wide * rnd.uniform(0.4, 1.0)))
    for _ in range(70):
        a, d = rnd.uniform(0, 2 * math.pi), rnd.uniform(0.3, 0.93)
        drops.append((math.cos(a) * d, math.sin(a) * d, rnd.uniform(0.014, 0.04)))
    px = []
    for y in range(size):
        for x in range(size):
            u = (x + 0.5) / size * 2 - 1
            v = (y + 0.5) / size * 2 - 1
            r = math.hypot(u, v)
            body = max(0.0, min(1.0, (noise(u * 0.5 + 0.5, v * 0.5 + 0.5) - 0.18 - 0.55 * r) * 4.5))
            clear = 1.0 - 0.9 * body
            for sx, sy, reach, wide in streaks:
                t = u * sx + v * sy
                if 0 < t < reach:
                    off = abs(u * sy - v * sx) / (wide * (1.0 - 0.65 * t / reach))
                    if off < 1:
                        clear *= 1.0 - 0.8 * (1.0 - off * off) * (1.0 - 0.95 * t / reach)
            for sx, sy, sr in drops:
                d = math.hypot(u - sx, v - sy)
                if d < sr:
                    clear *= 1.0 - min(1.0, 1.6 * (1.0 - d / sr))
            a = (1.0 - clear) * max(0.0, min(1.0, (0.99 - r) / 0.05))
            px.append((255, 255, 255, int(a * 255)))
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
        for name in ('organs.obj', 'SOURCES.txt'):      # what is inside the bodies (organs/make_organs.py)
            with open(os.path.join(HERE, 'organs', name), 'rb') as f:
                z.writestr('models/brutalgore/' + name, f.read())
    print(path)


if __name__ == '__main__':
    main()
