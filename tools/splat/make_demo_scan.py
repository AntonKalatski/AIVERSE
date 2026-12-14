#!/usr/bin/env python3
"""Synthetic Gaussian splat "scan" for demos/splat-scene (no real capture, so no licence questions).

Writes a binary little-endian 3DGS .ply (COLMAP RDF axes, like real scans) (x y z, f_dc_0..2, opacity logit, scale_0..2 log, rot_0..3 wxyz) of a
small garden: a mossy ground disc, stones, a trunk with a leafy crown and a few flowers. Deterministic (fixed
seed). Convert for shipping: splatconv garden.ply demos/splat-scene/scans/garden.aspl --max-sh 0
Usage: make_demo_scan.py out.ply [--count N]
"""
import math, random, struct, sys

SH_C0 = 0.28209479177387814


def dc(rgb):
    return [(c - 0.5) / SH_C0 for c in rgb]


def logit(a):
    a = min(max(a, 1e-4), 1 - 1e-4)
    return math.log(a / (1 - a))


def main():
    if len(sys.argv) < 2:
        print(__doc__); return 2
    out = sys.argv[1]
    n = int(sys.argv[sys.argv.index('--count') + 1]) if '--count' in sys.argv else 40000
    rnd = random.Random(20261214)
    splats = []

    def add(p, rgb, a, s, q=(1, 0, 0, 0)):
        splats.append((p, dc(rgb), logit(a), [math.log(max(x, 1e-4)) for x in s], q))

    def rq():
        u1, u2, u3 = rnd.random(), rnd.random(), rnd.random()
        return (math.sqrt(1 - u1) * math.sin(2 * math.pi * u2), math.sqrt(1 - u1) * math.cos(2 * math.pi * u2),
                math.sqrt(u1) * math.sin(2 * math.pi * u3), math.sqrt(u1) * math.cos(2 * math.pi * u3))

    ground = int(n * 0.55)
    for _ in range(ground):   # ground disc radius 4 m, flat splats, moss and soil
        r = 4.0 * math.sqrt(rnd.random()); t = rnd.random() * 2 * math.pi
        x, z = r * math.cos(t), r * math.sin(t)
        y = 0.04 * math.sin(x * 2.1) * math.cos(z * 1.7)
        moss = 0.5 + 0.5 * math.sin(x * 1.3 + z * 0.7)
        g = [0.18 + 0.12 * moss, 0.32 + 0.2 * moss, 0.12]
        soil = [0.36, 0.27, 0.18]
        k = rnd.random() * 0.35
        rgb = [g[i] * (1 - k) + soil[i] * k + rnd.uniform(-0.04, 0.04) for i in range(3)]
        add((x, y, z), rgb, 0.9, (0.06, 0.012, 0.06), (math.cos(t / 2), 0, math.sin(t / 2), 0))
    stones = [((-1.8, 0.0, 1.2), 0.45), ((2.1, 0.0, -0.6), 0.35), ((0.9, 0.0, 2.3), 0.25), ((-2.6, 0.0, -1.9), 0.4)]
    for c, rad in stones:
        for _ in range(int(n * 0.03)):
            u = rnd.uniform(-1, 1); t = rnd.random() * 2 * math.pi; s = math.sqrt(1 - u * u)
            d = (s * math.cos(t), abs(u) * 0.7, s * math.sin(t))
            p = (c[0] + d[0] * rad, c[1] + d[1] * rad, c[2] + d[2] * rad)
            v = 0.45 + 0.15 * d[1] + rnd.uniform(-0.05, 0.05)
            add(p, [v, v * 0.97, v * 0.92], 0.95, (0.05, 0.05, 0.02), rq())
    for _ in range(int(n * 0.06)):   # trunk
        h = rnd.random() * 1.8; t = rnd.random() * 2 * math.pi; rr = 0.16 - 0.04 * h / 1.8
        add((rr * math.cos(t), h, rr * math.sin(t)), [0.30 + rnd.uniform(-0.03, 0.03), 0.2, 0.12], 0.95,
            (0.03, 0.08, 0.03), (math.cos(t / 2), 0, math.sin(t / 2), 0))
    for _ in range(int(n * 0.22)):   # crown: ellipsoid of leaf clusters
        u = rnd.uniform(-1, 1); t = rnd.random() * 2 * math.pi; s = math.sqrt(1 - u * u); r = rnd.random() ** 0.3
        p = (1.3 * r * s * math.cos(t), 2.4 + 0.9 * r * u, 1.3 * r * s * math.sin(t))
        light = 0.6 + 0.4 * (u * 0.5 + 0.5)
        add(p, [0.14 * light, (0.42 + rnd.uniform(-0.08, 0.08)) * light, 0.1 * light], 0.8, (0.07, 0.05, 0.03), rq())
    rest = n - len(splats)
    for k in range(max(0, rest)):   # flowers
        r = 1.2 + 2.4 * math.sqrt(rnd.random()); t = rnd.random() * 2 * math.pi
        col = [(0.95, 0.85, 0.2), (0.9, 0.3, 0.45), (0.85, 0.85, 0.95)][k % 3]
        add((r * math.cos(t), 0.08 + 0.1 * rnd.random(), r * math.sin(t)), col, 0.9, (0.025, 0.02, 0.025), rq())

    props = ['x', 'y', 'z', 'f_dc_0', 'f_dc_1', 'f_dc_2', 'opacity', 'scale_0', 'scale_1', 'scale_2',
             'rot_0', 'rot_1', 'rot_2', 'rot_3']
    head = 'ply\nformat binary_little_endian 1.0\nelement vertex %d\n' % len(splats)
    head += ''.join('property float %s\n' % p for p in props) + 'end_header\n'
    with open(out, 'wb') as f:
        f.write(head.encode('ascii'))
        for p, c, a, s, q in splats:   # built Y-up (engine RUB); .ply is RDF: 180 deg about X
            f.write(struct.pack('<14f', p[0], -p[1], -p[2], *c, a, *s, q[0], q[1], -q[2], -q[3]))
    print('wrote %d splats' % len(splats))
    return 0


if __name__ == '__main__':
    sys.exit(main())
