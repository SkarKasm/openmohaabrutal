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


RATE = 22050


def wav(samples):
    # mono, 16 bit, as loud as it goes
    top = max(abs(x) for x in samples) or 1.0
    data = b''.join(struct.pack('<h', int(x / top * 30000)) for x in samples)
    return (b'RIFF' + struct.pack('<I', 36 + len(data)) + b'WAVEfmt ' + struct.pack('<IHHIIHH', 16, 1, 1, RATE, RATE * 2, 2, 16)
            + b'data' + struct.pack('<I', len(data)) + data)


def noise_band(rnd, n, cut):
    # noise with what is above cut (a function of the time, Hz) taken out, twice over
    a = b = 0.0
    out = []
    for i in range(n):
        k = 1 - math.exp(-2 * math.pi * cut(i / RATE) / RATE)
        a += k * (rnd.uniform(-1, 1) - a)
        b += k * (a - b)
        out.append(b)
    return out


def xray_fly(secs=2.6, seed=31):
    # the kill cam's bullet: air tearing past, slowing and falling in pitch, over a low hum
    rnd = random.Random(seed)
    n = int(secs * RATE)
    air = noise_band(rnd, n, lambda t: 500 + 3200 * math.exp(-t * 1.5))
    out, ph = [], 0.0
    for i, x in enumerate(air):
        t = i / RATE
        ph += 2 * math.pi * (46 + 70 * math.exp(-t * 1.8)) / RATE
        flutter = 0.75 + 0.25 * math.sin(2 * math.pi * (9 + 16 * math.exp(-t)) * t)
        env = min(1.0, t / 0.03) * min(1.0, (secs - t) / 0.7)
        out.append(env * (x * flutter * (0.5 + 2.2 * math.exp(-t * 2.2)) + 0.10 * math.sin(ph)))
    return wav(out)


def xray_hit(secs=1.3, seed=37):
    # into bone, slowed down: a deep thud and a run of cracks
    rnd = random.Random(seed)
    n = int(secs * RATE)
    out = [0.0] * n
    ph = 0.0
    for i in range(n):
        t = i / RATE
        ph += 2 * math.pi * (38 + 60 * math.exp(-t * 14)) / RATE
        out[i] = 0.9 * math.sin(ph) * math.exp(-t * 5)
    for _ in range(26):
        at = int(RATE * 0.55 * rnd.random() ** 2.2)
        f, d, g = rnd.uniform(700, 3400), rnd.uniform(60, 220), rnd.uniform(0.12, 0.6)
        for i in range(at, min(n, at + RATE // 12)):
            t = (i - at) / RATE
            out[i] += g * math.exp(-t * d) * (0.6 * math.sin(2 * math.pi * f * t) + 0.7 * rnd.uniform(-1, 1))
    return wav(out)


def xray_out(secs=1.5, seed=41):
    # out of the back of him: a wet slap, and it is gone
    rnd = random.Random(seed)
    n = int(secs * RATE)
    slap = noise_band(rnd, n, lambda t: 300 + 2600 * math.exp(-t * 9))
    out, ph = [], 0.0
    for i, x in enumerate(slap):
        t = i / RATE
        ph += 2 * math.pi * (34 + 50 * math.exp(-t * 10)) / RATE
        out.append(min(1.0, t / 0.004) * (2.4 * x * math.exp(-t * 4.5) + 0.7 * math.sin(ph) * math.exp(-t * 4)))
    return wav(out)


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
        # the sniper kill cam: the blue at a man's edges, and its sounds
        z.writestr('textures/brutalgore/xray.tga', tga(8, 8, [(56, 133, 242, 255)] * 64))
        z.writestr('sound/brutalgore/xray_fly.wav', xray_fly())
        z.writestr('sound/brutalgore/xray_hit.wav', xray_hit())
        z.writestr('sound/brutalgore/xray_out.wav', xray_out())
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
