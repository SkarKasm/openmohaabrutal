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


def bullet(w=256, h=256, seed=43):
    # a rifle bullet's jacket, unrolled: round it across, base to tip from the top down. Copper,
    # drawn lengthways, the rifling's four slanting cuts, a knurled groove, lead at the base
    rnd = random.Random(seed)
    draw = [rnd.uniform(-1, 1) for _ in range(w)]
    fine = [0.5 * draw[x] + 0.3 * draw[(x + 1) % w] + 0.2 * draw[(x + 2) % w] for x in range(w)]
    cuts = [(rnd.random(), rnd.uniform(0.1, 0.8), rnd.uniform(0.05, 0.3), rnd.uniform(-0.05, 0.05), rnd.uniform(-1, 1)) for _ in range(46)]
    px = []
    for y in range(h):
        v = (y + 0.5) / h
        for x in range(w):
            u = (x + 0.5) / w
            r, g, b = 226.0, 134.0, 78.0
            k = 1.0 + 0.10 * fine[x] + 0.05 * math.sin(2 * math.pi * 3 * u + 9 * v) * math.sin(11 * v)
            if v < 0.05:
                r, g, b = 142.0, 138.0, 134.0           # the lead, where the jacket is open
                k = 0.8 + 0.1 * fine[x]
            elif v < 0.075:
                k *= 0.62
            if 0.07 < v < 0.66:                          # the lands' marks, along with the twist
                p = (u * 4 + v * 0.9) % 1.0
                e = abs(p - 0.5)
                if e < 0.13:
                    k *= 0.66 if e < 0.10 else 1.25
                    r, g, b = r * 0.96, g * 0.98, b * 1.02
            if 0.36 < v < 0.40:                          # the cannelure
                k *= 0.45 if (u * 44) % 1.0 < 0.5 else 0.8
            for cu, cv, cl, sl, tone in cuts:
                t = (v - cv) / cl
                if 0 < t < 1:
                    d = abs((u - cu - sl * t + 0.5) % 1.0 - 0.5) * w
                    if d < 1.1:
                        k *= 1 + 0.35 * tone * (1.1 - d)
            soot = max(0.0, 0.30 - v) * 0.9              # blackened towards the base
            k *= 1 - soot
            px.append(tuple(max(0, min(255, int(c * k))) for c in (r, g, b)) + (255,))
    return tga(w, h, px)


def bullet_trail(w=4, h=32):
    # across it: thicker at its two edges, nothing outside them
    px = []
    for y in range(h):
        v = abs((y + 0.5) / h * 2 - 1)
        a = (0.45 + 0.55 * v ** 3) * min(1.0, (1 - v) / 0.3)
        px += [(255, 255, 255, int(255 * a))] * w
    return tga(w, h, px)


def muzzle_flash(size=128, seed=47):
    # a torn star of burning powder, hottest in the middle
    rnd = random.Random(seed)
    arms = [(rnd.uniform(0, 2 * math.pi), rnd.uniform(0.35, 0.98), rnd.uniform(0.10, 0.24)) for _ in range(11)]
    px = []
    for y in range(size):
        for x in range(size):
            u, v = (x + 0.5) / size * 2 - 1, (y + 0.5) / size * 2 - 1
            r, ang = math.hypot(u, v), math.atan2(v, u)
            a = 1.1 * math.exp(-(r / 0.26) ** 2)
            for at, reach, wide in arms:
                d = abs((ang - at + math.pi) % (2 * math.pi) - math.pi)
                a += 0.75 * math.exp(-(d / wide) ** 2) * max(0.0, 1 - r / reach) ** 1.3
            a = max(0.0, min(1.0, a * min(1.0, (1 - r) / 0.12)))
            px.append((255, int(255 * min(1.0, 0.72 + 0.4 * a)), int(255 * min(1.0, 0.35 + 0.75 * a * a)), int(255 * a)))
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
        # the sniper kill cam: the sheen at a man's edges, its bullet, the shot, and its sounds
        z.writestr('textures/brutalgore/xray.tga', tga(8, 8, [(104, 118, 134, 255)] * 64))
        z.writestr('textures/brutalgore/bullet.tga', bullet())
        z.writestr('textures/brutalgore/bullettrail.tga', bullet_trail())
        z.writestr('textures/brutalgore/muzzleflash.tga', muzzle_flash())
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
        for name, to in (('dog.obj', 'dog.obj'), ('SOURCES.txt', 'DOG-SOURCES.txt')):      # and inside the dogs (dog/make_dog.py)
            with open(os.path.join(HERE, 'dog', name), 'rb') as f:
                z.writestr('models/brutalgore/' + to, f.read())
    print(path)


if __name__ == '__main__':
    main()
