#!/usr/bin/env python3
"""Generate the SHATTER street scene: an eight-storey residential building, its neighbours, a street and a sedan,
as glTF + procedural PBR textures + a renderbench recipe (engine renderer: PBR, sun shadows, dynamic GI, physical
sky, PRISMA). Everything is procedural (numpy + Pillow); no downloaded assets.

Usage: python3 shatter_street.py <output-folder> [--shatter] [--frame] [--shoot 3 | --shoot 2,3,4]
Writes street.gltf, street.bin, textures/*.png and scene.json. With --shatter the hero building and the first car are
left out of street.gltf: the building's solids go to hero_solids.json, the placement for the SHATTER simulation to
layout.json and the shared materials to materials.json (tools/renderbench/shatter_collapse.py builds the animated
destruction from them). Run fetch_street_car.py into the same folder first
for the detailed car (otherwise a simple lofted sedan is generated).
The hero building occupies x -9..9, z -12..0 (front facade at z = 0 facing +Z); the car is parked at the kerb.
"""
import json
import math
import sys
from pathlib import Path

import numpy as np
from PIL import Image

OUT = Path(sys.argv[1] if len(sys.argv) > 1 else ".")
SHATTER = "--shatter" in sys.argv[2:]
FRAME = "--frame" in sys.argv[2:]  # hero building as a column frame with an open ground floor
# --shoot 3 or --shoot 2,3,4: front columns (left to right, from 0) the player cuts in the frame demo
SHOOT = next(([int(v) for v in sys.argv[i + 1].split(",")] for i, a in enumerate(sys.argv) if a == "--shoot" and i + 1 < len(sys.argv)), None)
CAPTURE = None  # list of (key, lo, hi, tile) while the destructible building is generated
TEX = OUT / "textures"
RNG = np.random.default_rng(20261214)

# ----------------------------------------------------------------------------------- textures


def fbm(size, octaves, base_freq, persistence=0.55, aniso=(1.0, 1.0), rng=RNG):
    """Periodic fractal noise in [0,1] via spectral filtering (tiles seamlessly)."""
    fy = np.fft.fftfreq(size)[:, None] * size * aniso[1]
    fx = np.fft.fftfreq(size)[None, :] * size * aniso[0]
    r = np.sqrt(fx * fx + fy * fy) + 1e-6
    out = np.zeros((size, size))
    amp, freq = 1.0, base_freq
    for _ in range(octaves):
        band = np.exp(-((np.log2(r) - math.log2(freq)) ** 2) / 0.5)
        spec = np.fft.fft2(rng.standard_normal((size, size))) * band
        layer = np.real(np.fft.ifft2(spec))
        out += amp * layer / (layer.std() + 1e-9)
        amp *= persistence
        freq *= 2
    out -= out.min()
    return out / out.max()


def normal_from_height(h, strength):
    dx = (np.roll(h, -1, 1) - np.roll(h, 1, 1)) * 0.5 * strength
    dy = (np.roll(h, -1, 0) - np.roll(h, 1, 0)) * 0.5 * strength
    n = np.stack([-dx, dy, np.ones_like(h)], -1)
    n /= np.linalg.norm(n, axis=-1, keepdims=True)
    return n * 0.5 + 0.5


def save(name, arr):
    TEX.mkdir(parents=True, exist_ok=True)
    Image.fromarray(np.clip(arr * 255 + 0.5, 0, 255).astype(np.uint8)).save(TEX / name, optimize=True)
    return "textures/" + name


def srgb(linear):
    return np.where(linear <= 0.0031308, linear * 12.92, 1.055 * np.power(np.maximum(linear, 0), 1 / 2.4) - 0.055)


def orm(rough, metal=0.0, occ=None):
    occ = np.ones_like(rough) if occ is None else occ
    return np.stack([occ, rough, np.full_like(rough, metal)], -1)


def tex_set(name, lin, rough, height, strength, metal=0.0, occ=None):
    return (save(f"{name}_albedo.png", srgb(np.clip(lin, 0, 1))), save(f"{name}_orm.png", orm(np.clip(rough, 0.02, 1), metal, occ)),
            save(f"{name}_normal.png", normal_from_height(height, strength)))


def plaster(name, tint, size=1024):
    """Facade render: fine grain, large soft blotches, rain streaks (texture spans 4 m)."""
    grain = fbm(size, 3, 96)
    blotch = fbm(size, 3, 3)
    streak = fbm(size, 3, 24, aniso=(1.0, 0.08))
    lin = (0.27 + 0.05 * blotch - 0.06 * streak * blotch + 0.025 * grain)[..., None] * np.array(tint)
    rough = 0.82 + 0.1 * grain
    return tex_set(name, lin, rough, grain * 0.7 + blotch * 0.3, 1.6)


def rustication(size=1024):
    """Ground-floor stone courses: 0.5 m blocks, 0.6 m tall, deep joints (texture spans 2 m)."""
    v = np.arange(size)[:, None] / size
    u = np.arange(size)[None, :] / size
    row = np.floor(v * 3.33).astype(int)
    local_v = (v * 3.33) % 1.0
    local_u = (u * 4 + 0.5 * (row % 2)) % 1.0
    joint = np.clip(np.minimum(np.minimum(local_v, 1 - local_v) * 60, np.minimum(local_u, 1 - local_u) * 70), 0, 1)
    stone = fbm(size, 4, 16)
    tone = 0.2 + 0.04 * fbm(size, 2, 4)
    lin = (tone + 0.04 * stone)[..., None] * np.array([0.95, 0.9, 0.82]) * (0.45 + 0.55 * joint[..., None])
    rough = 0.75 + 0.2 * stone
    return tex_set("rustic", lin, rough, joint * 0.85 + stone * 0.15, 9.0)


def asphalt(size=1024):
    """Worn asphalt with aggregate, patching and cracks (texture spans 6 m)."""
    agg = fbm(size, 2, 220)
    patch = fbm(size, 3, 2)
    crack_field = fbm(size, 4, 6)
    crack = np.clip(1 - np.abs(crack_field - 0.5) * 90, 0, 1) * (fbm(size, 2, 3) > 0.55)
    lin = 0.035 + 0.02 * agg + 0.012 * (patch > 0.6) - 0.025 * crack
    lin = np.stack([lin, lin * 1.0, lin * 1.03], -1)
    rough = 0.88 - 0.1 * (patch > 0.6) + 0.1 * agg
    return tex_set("asphalt", lin, rough, agg * 0.5 - crack * 1.5, 3.0)


def paving(size=1024):
    """Concrete pavers 0.3 m (texture spans 2.4 m: 8 x 8 tiles)."""
    v = np.arange(size)[:, None] / size
    u = np.arange(size)[None, :] / size
    lu, lv = (u * 8) % 1, (v * 8) % 1
    joint = np.clip(np.minimum(np.minimum(lu, 1 - lu), np.minimum(lv, 1 - lv)) * 50, 0, 1)
    tile = (np.floor(u * 8) * 7 + np.floor(v * 8) * 13) % 5 / 5.0
    grain = fbm(size, 3, 64)
    lin = (0.15 + 0.03 * tile + 0.03 * grain)[..., None] * np.array([1.0, 0.98, 0.94]) * (0.5 + 0.5 * joint[..., None])
    return tex_set("paving", lin, 0.8 + 0.15 * grain, joint * 0.7 + grain * 0.3, 5.0)


def granite(size=512):
    speck = fbm(size, 2, 120)
    lin = (0.2 + 0.18 * (speck > 0.62) + 0.05 * fbm(size, 3, 20))[..., None] * np.array([0.95, 0.93, 0.92])
    return tex_set("granite", lin, 0.45 + 0.2 * speck, speck, 1.0)


def concrete(size=1024):
    big, mid, fine = fbm(size, 3, 2), fbm(size, 4, 12), fbm(size, 3, 96)
    pores = (fbm(size, 2, 160) > 0.82).astype(float)
    lin = 0.22 + 0.05 * big + 0.03 * mid + 0.025 * fine - 0.05 * pores
    lin = np.stack([lin, lin * 0.98, lin * 0.95], -1)
    return tex_set("concrete", lin, 0.85 + 0.1 * fine, mid * 0.4 + fine * 0.6 - pores * 0.8, 2.0)


def fracture(size=1024):
    """Broken concrete: aggregate stones in grey paste, sharp relief, dusty."""
    paste, mid, fine = fbm(size, 4, 6), fbm(size, 4, 24), fbm(size, 3, 128)
    stones = fbm(size, 3, 40)
    agg = np.clip((stones - 0.58) * 6, 0, 1)
    tone = fbm(size, 2, 10)
    lin = 0.3 + 0.06 * paste + 0.04 * fine - 0.07 * agg * (tone - 0.3)
    lin = np.stack([lin * (1 + 0.04 * agg), lin, lin * (0.96 - 0.03 * agg)], -1)
    height = 0.5 * mid + 0.3 * fine + 0.6 * agg
    return tex_set("fracture", lin, 0.92 + 0.06 * fine, height, 6.0)


def board_concrete(size=1024):
    """Board-formed exposed concrete: horizontal plank marks, tie holes, grey with light staining."""
    base = concrete_noise = fbm(size, 4, 8)
    fine = fbm(size, 3, 110)
    y = np.arange(size)[:, None] / size
    planks = ((y * 8) % 1.0)
    seam = np.exp(-((planks - 0.0) ** 2) / 0.0004) + np.exp(-((planks - 1.0) ** 2) / 0.0004)
    grain = fbm(size, 3, 40, aniso=(0.15, 1.0))
    holes = np.zeros((size, size))
    for cy in range(size // 16, size, size // 4):
        for cx in range(size // 8, size, size // 4):
            yy, xx = np.ogrid[-cy:size - cy, -cx:size - cx]
            holes += (xx * xx + yy * yy < (size // 160) ** 2)
    lin = 0.36 + 0.06 * base + 0.03 * grain + 0.02 * fine - 0.05 * seam - 0.12 * holes
    lin = np.stack([lin, lin * 0.99, lin * 0.97], -1)
    height = 0.4 * grain + 0.2 * fine - 0.6 * seam - holes
    return tex_set("board", lin, 0.8 + 0.1 * fine, height, 3.0)


def wallpaper(size=512):
    v = np.arange(size)[:, None] / size
    stripe = 0.5 + 0.5 * np.sin(np.arange(size)[None, :] / size * 2 * math.pi * 12)
    lin = (0.5 + 0.04 * stripe + 0.02 * fbm(size, 2, 32))[..., None] * np.array([0.78, 0.66, 0.5]) + 0 * v[..., None]
    return tex_set("wallpaper", lin, np.full((size, size), 0.9), stripe * 0.1, 0.5)


def parquet(size=1024):
    u = np.arange(size)[None, :] / size
    v = np.arange(size)[:, None] / size
    board = np.floor(u * 10).astype(int)
    off = (board * 0.37) % 1.0
    local = (v + off) * 3 % 1.0
    grain = fbm(size, 3, 40, aniso=(1.0, 0.1))
    tone = 0.18 + 0.05 * ((board * 7) % 3) / 3
    lin = (tone + 0.06 * grain)[..., None] * np.array([1.0, 0.62, 0.36])
    seam = np.clip(np.minimum(np.minimum((u * 10) % 1, 1 - (u * 10) % 1) * 40, np.minimum(local, 1 - local) * 40), 0, 1)
    lin = lin * (0.4 + 0.6 * seam[..., None])
    return tex_set("parquet", lin, 0.45 + 0.2 * grain, seam * 0.6 + grain * 0.2, 3.0)


def tread(size=512):
    u = np.arange(size)[None, :] / size
    v = np.arange(size)[:, None] / size
    groove = (np.abs(((u * 4) % 1) - 0.5) < 0.06) | (np.abs(((v * 24 + (u * 4 // 1) * 0.5) % 1) - 0.5) < 0.12) & (np.abs(((u * 4) % 1) - 0.5) > 0.2)
    h = 1 - groove.astype(float) * 0.8
    lin = np.full((size, size, 3), 0.025)
    return tex_set("tread", lin, 0.78 + 0.1 * fbm(size, 2, 64), h, 4.0)

# ----------------------------------------------------------------------------------- geometry


class Mesh:
    def __init__(self):
        self.p, self.n, self.uv, self.i = [], [], [], []

    def tri(self, a, b, c, n, uva, uvb, uvc):
        base = len(self.p)
        self.p += [a, b, c]
        self.n += [n, n, n]
        self.uv += [uva, uvb, uvc]
        self.i += [base, base + 1, base + 2]

    def quad(self, a, b, c, d, n, uvs):
        base = len(self.p)
        self.p += [a, b, c, d]
        self.n += [n] * 4
        self.uv += uvs
        self.i += [base, base + 1, base + 2, base, base + 2, base + 3]

    @property
    def triangles(self):
        return len(self.i) // 3


MESHES = {}  # material key -> Mesh (world space, merged)


def mesh(key):
    if key not in MESHES:
        MESHES[key] = Mesh()
    return MESHES[key]


def box(key, lo, hi, tile=1.0):
    """Axis-aligned box, UVs in metres / tile on every face (world planar)."""
    if CAPTURE is not None:
        if min(hi[i] - lo[i] for i in range(3)) > 1e-5:
            CAPTURE.append((key, [float(v) for v in lo], [float(v) for v in hi], float(tile)))
        return
    m = mesh(key)
    x0, y0, z0 = lo
    x1, y1, z1 = hi
    if x1 - x0 <= 1e-5 or y1 - y0 <= 1e-5 or z1 - z0 <= 1e-5:
        return
    t = 1.0 / tile
    faces = [
        ((x1, y0, z1), (x1, y0, z0), (x1, y1, z0), (x1, y1, z1), (1, 0, 0), lambda p: (-p[2] * t, -p[1] * t)),
        ((x0, y0, z0), (x0, y0, z1), (x0, y1, z1), (x0, y1, z0), (-1, 0, 0), lambda p: (p[2] * t, -p[1] * t)),
        ((x0, y1, z1), (x1, y1, z1), (x1, y1, z0), (x0, y1, z0), (0, 1, 0), lambda p: (p[0] * t, p[2] * t)),
        ((x0, y0, z0), (x1, y0, z0), (x1, y0, z1), (x0, y0, z1), (0, -1, 0), lambda p: (p[0] * t, p[2] * t)),
        ((x0, y0, z1), (x1, y0, z1), (x1, y1, z1), (x0, y1, z1), (0, 0, 1), lambda p: (p[0] * t, -p[1] * t)),
        ((x1, y0, z0), (x0, y0, z0), (x0, y1, z0), (x1, y1, z0), (0, 0, -1), lambda p: (-p[0] * t, -p[1] * t)),
    ]
    for a, b, c, d, n, uv in faces:
        m.quad(a, b, c, d, n, [uv(a), uv(b), uv(c), uv(d)])


def cylinder(key, a, b, r, seg=12, caps=True, tile=1.0):
    if CAPTURE is not None:  # destructible: a square pipe of the same size
        lo = [min(a[i], b[i]) - (r if abs(a[i] - b[i]) < 1e-6 else 0) for i in range(3)]
        hi = [max(a[i], b[i]) + (r if abs(a[i] - b[i]) < 1e-6 else 0) for i in range(3)]
        return box(key, lo, hi, tile)
    a, b = np.array(a, float), np.array(b, float)
    axis = b - a
    length = np.linalg.norm(axis)
    w = axis / length
    h = np.array([0, 1, 0]) if abs(w[1]) < 0.9 else np.array([1, 0, 0])
    u = np.cross(h, w); u /= np.linalg.norm(u)
    v = np.cross(w, u)
    m = mesh(key)
    for k in range(seg):
        t0, t1 = 2 * math.pi * k / seg, 2 * math.pi * (k + 1) / seg
        d0, d1 = u * math.cos(t0) + v * math.sin(t0), u * math.cos(t1) + v * math.sin(t1)
        nm = (d0 + d1) / np.linalg.norm(d0 + d1)
        base = len(m.p)
        for p, n, uv in ((a + d0 * r, d0, (k / seg, 0)), (a + d1 * r, d1, ((k + 1) / seg, 0)),
                         (b + d1 * r, d1, ((k + 1) / seg, length / tile)), (b + d0 * r, d0, (k / seg, length / tile))):
            m.p.append(p.tolist()); m.n.append(n.tolist()); m.uv.append(list(uv))
        m.i += [base, base + 1, base + 2, base, base + 2, base + 3]
        if caps:
            for c, s in ((a, -1), (b, 1)):
                m.tri(c.tolist(), (c + d1 * r).tolist(), (c + d0 * r).tolist(), (w * s).tolist(), (0.5, 0.5), (0, 0), (1, 0))
        del nm


def lathe(key, centre, axis_dir, profile, seg=32, tile=1.0):
    """Surface of revolution: profile [(radius, offset along axis)], smooth normals."""
    c = np.array(centre, float)
    w = np.array(axis_dir, float); w /= np.linalg.norm(w)
    h = np.array([0, 1, 0]) if abs(w[1]) < 0.9 else np.array([1, 0, 0])
    u = np.cross(h, w); u /= np.linalg.norm(u)
    v = np.cross(w, u)
    m = mesh(key)
    base = len(m.p)
    prof = np.array(profile, float)
    # Profile tangents for normals.
    tang = np.gradient(prof, axis=0)
    for k in range(seg + 1):
        t = 2 * math.pi * k / seg
        d = u * math.cos(t) + v * math.sin(t)
        for j, (r, o) in enumerate(prof):
            dr, do = tang[j]
            n = d * do - w * dr
            n /= max(np.linalg.norm(n), 1e-9)
            m.p.append((c + d * r + w * o).tolist()); m.n.append(n.tolist()); m.uv.append([k / seg * 4, j / len(prof)])
    rows = len(prof)
    for k in range(seg):
        for j in range(rows - 1):
            a0 = base + k * rows + j
            b0 = base + (k + 1) * rows + j
            m.i += [a0, b0, a0 + 1, a0 + 1, b0, b0 + 1]

# ----------------------------------------------------------------------------------- building


def facade_wall(key, plane_axis, plane_pos, facing, run_lo, run_hi, y_lo, y_hi, holes, thick, tile):
    """A wall in a vertical plane with rectangular openings, as boxes between the openings.
    plane_axis 2: wall along X at z = plane_pos (outer face), facing +1/-1; plane_axis 0: along Z at x = plane_pos."""
    xs = sorted({run_lo, run_hi} | {h[0] for h in holes} | {h[1] for h in holes})
    ys = sorted({y_lo, y_hi} | {h[2] for h in holes} | {h[3] for h in holes})
    for j in range(len(ys) - 1):
        ya, yb = ys[j], ys[j + 1]
        # merge consecutive solid cells in this row into one box
        start = None
        for i in range(len(xs)):
            solid = False
            if i < len(xs) - 1:
                xa, xb = xs[i], xs[i + 1]
                cx, cy = (xa + xb) / 2, (ya + yb) / 2
                solid = not any(h[0] < cx < h[1] and h[2] < cy < h[3] for h in holes)
            if solid and start is None:
                start = xs[i]
            if not solid and start is not None:
                end = xs[i]
                outer, inner = plane_pos, plane_pos - facing * thick
                lo_d, hi_d = min(outer, inner), max(outer, inner)
                if plane_axis == 2:
                    box(key, (start, ya, lo_d), (end, yb, hi_d), tile)
                else:
                    box(key, (lo_d, ya, start), (hi_d, yb, end), tile)
                start = None


def along(plane_axis, plane_pos, facing, a, depth, y):
    """Point at run coordinate a, height y, `depth` metres out of the outer face (negative = inside)."""
    d = plane_pos + facing * depth
    return (a, y, d) if plane_axis == 2 else (d, y, a)


def oriented_box(key, plane_axis, plane_pos, facing, a0, a1, y0, y1, d0, d1, tile=1.0):
    p = along(plane_axis, plane_pos, facing, a0, d0, y0)
    q = along(plane_axis, plane_pos, facing, a1, d1, y1)
    box(key, tuple(min(p[i], q[i]) for i in range(3)), tuple(max(p[i], q[i]) for i in range(3)), tile)


def window(plane_axis, plane_pos, facing, a0, a1, y0, y1, curtain, shop=False):
    fr, depth = 0.065, -0.14  # frame profile and set-back of the frame plane
    oriented_box("frame", plane_axis, plane_pos, facing, a0, a1, y0, y0 + fr, depth - 0.08, depth)
    oriented_box("frame", plane_axis, plane_pos, facing, a0, a1, y1 - fr, y1, depth - 0.08, depth)
    oriented_box("frame", plane_axis, plane_pos, facing, a0, a0 + fr, y0, y1, depth - 0.08, depth)
    oriented_box("frame", plane_axis, plane_pos, facing, a1 - fr, a1, y0, y1, depth - 0.08, depth)
    if not shop:
        mid = (a0 + a1) / 2
        oriented_box("frame", plane_axis, plane_pos, facing, mid - fr / 2, mid + fr / 2, y0, y1, depth - 0.08, depth)
        tr = y0 + (y1 - y0) * 0.72
        oriented_box("frame", plane_axis, plane_pos, facing, a0, a1, tr - fr / 2, tr + fr / 2, depth - 0.08, depth)
        # sill: painted steel drip, projects past the facade
        oriented_box("sill", plane_axis, plane_pos, facing, a0 - 0.05, a1 + 0.05, y0 - 0.04, y0, -0.16, 0.08)
    oriented_box("glass", plane_axis, plane_pos, facing, a0 + fr, a1 - fr, y0 + fr, y1 - fr, depth - 0.045, depth - 0.035)
    if curtain is not None:
        side, colour = curtain
        w = (a1 - a0) * 0.42
        c0, c1 = (a0 + 0.02, a0 + w) if side == 0 else (a1 - w, a1 - 0.02)
        oriented_box(f"curtain{colour}", plane_axis, plane_pos, facing, c0, c1, y0 + 0.05, y1 - 0.02, depth - 0.25, depth - 0.23)


def frame_columns(x0, x1, z0, z1, bays_front):
    """Reinforced-concrete frame of the hero building: 0.6 m square columns at every front/back bay line, at the corners
    and mid-side, standing 0.25 m proud of the facade, and two interior columns. Rects [x0, z0, x1, z1, perimeter]."""
    cols = []
    bay = (x1 - x0) / bays_front
    for k in range(bays_front + 1):
        xc = x0 + bay * k
        cols.append([xc - 0.3, z1 - 0.35, xc + 0.3, z1 + 0.25, True])
        cols.append([xc - 0.3, z0 - 0.25, xc + 0.3, z0 + 0.35, True])
    zm = (z0 + z1) / 2
    cols.append([x1 - 0.35, zm - 0.3, x1 + 0.25, zm + 0.3, True])
    cols.append([x0 - 0.25, zm - 0.3, x0 + 0.35, zm + 0.3, True])
    for xc in (x0 + (x1 - x0) / 3, x0 + 2 * (x1 - x0) / 3):
        cols.append([xc - 0.3, zm - 0.3, xc + 0.3, zm + 0.3, False])
    return cols


def building(x0, x1, z0, z1, floors, ground_h, floor_h, bays_front, bays_side, plaster_key, hero, seed, frame=False):
    rng = np.random.default_rng(seed)
    t = 0.4
    top = ground_h + (floors - 1) * floor_h
    plinth = 0.45
    # Plinth (granite) around the base.
    box("granite", (x0 - 0.06, 0, z1 - t), (x1 + 0.06, plinth, z1 + 0.06), 1.0)
    box("granite", (x0 - 0.06, 0, z0 - 0.06), (x1 + 0.06, plinth, z0 + t), 1.0)
    box("granite", (x0 - 0.06, 0, z0), (x0 + t, plinth, z1), 1.0)
    box("granite", (x1 - t, 0, z0), (x1 + 0.06, plinth, z1), 1.0)
    faces = [(2, z1, 1, x0, x1, bays_front), (2, z0, -1, x0, x1, bays_front), (0, x1, 1, z0 + t, z1 - t, bays_side),
             (0, x0, -1, z0 + t, z1 - t, bays_side)]
    for fi, (axis, pos, facing, r0, r1, bays) in enumerate(faces):
        bay = (r1 - r0) / bays
        for f in range(floors):
            fy0 = plinth if f == 0 else ground_h + (f - 1) * floor_h
            fy1 = ground_h + f * floor_h
            holes = []
            for b in range(bays):
                c = r0 + bay * (b + 0.5)
                if f == 0:
                    if fi == 0 and b == bays // 2:  # entrance
                        holes.append((c - 0.8, c + 0.8, plinth, plinth + 2.6))
                    elif fi == 0:
                        holes.append((c - 1.05, c + 1.05, plinth + 0.45, ground_h - 0.55))
                    else:
                        holes.append((c - 0.65, c + 0.65, plinth + 1.0, ground_h - 0.8))
                else:
                    holes.append((c - 0.72, c + 0.72, fy0 + 0.85, fy0 + 2.45))
            key = "rustic" if f == 0 else plaster_key
            if frame and f == 0 and fi == 0:
                # Open ground floor: the front stands on its columns; the shop fronts are set back 1.8 m.
                sb = z1 - 1.8
                box("paving", (x0 + t, plinth, sb), (x1 - t, plinth + 0.03, z1 + 0.05), 2.4)
                box("frame", (x0 + t, plinth, sb - 0.08), (x1 - t, plinth + 0.25, sb), 1.0)
                box("frame", (x0 + t, ground_h - 0.75, sb - 0.08), (x1 - t, ground_h - 0.25, sb), 1.0)
                n = int(round((x1 - x0 - 2 * t) / 1.5))
                for k in range(n + 1):
                    xm = x0 + t + (x1 - x0 - 2 * t) * k / n
                    box("frame", (xm - 0.04, plinth, sb - 0.08), (xm + 0.04, ground_h - 0.25, sb), 1.0)
                box("glass", (x0 + t, plinth + 0.25, sb - 0.05), (x1 - t, ground_h - 0.75, sb - 0.04), 1.0)
                continue
            facade_wall(key, axis, pos, facing, r0, r1, fy0, fy1, holes, t, 2.0 if f == 0 else 4.0)
            for (h0, h1, hy0, hy1) in holes:
                if f == 0 and fi == 0 and abs((h0 + h1) / 2 - (r0 + bay * (bays // 2 + 0.5))) < 0.01:
                    # entrance: door leaves with glass, canopy
                    oriented_box("door", axis, pos, facing, h0 + 0.05, h1 - 0.05, hy0, hy1 - 0.05, -0.25, -0.18)
                    oriented_box("glass", axis, pos, facing, h0 + 0.2, h1 - 0.2, hy0 + 1.0, hy1 - 0.25, -0.17, -0.16)
                    oriented_box("steel", axis, pos, facing, h0 - 0.5, h1 + 0.5, hy1 + 0.35, hy1 + 0.45, 0, 1.4)
                    continue
                curtain = (int(rng.integers(0, 2)), int(rng.integers(0, 3))) if rng.random() < 0.45 and f > 0 else None
                window(axis, pos, facing, h0, h1, hy0, hy1, curtain, shop=(f == 0 and fi == 0))
            # band course at the floor line (the frame shows its slab edges instead)
            if f > 0 and not frame:
                oriented_box(plaster_key + "_trim", axis, pos, facing, r0 - (t if axis == 2 else 0), r1 + (t if axis == 2 else 0),
                             fy0 - 0.08, fy0 + 0.08, -0.05, 0.07, 2.0)
        # cornice and parapet
        ext = t if axis == 2 else 0
        for k, (dy, out) in enumerate([(0.0, 0.12), (0.18, 0.28), (0.34, 0.42)]):
            oriented_box(plaster_key + "_trim", axis, pos, facing, r0 - ext - out * 0, r1 + ext + out * 0,
                         top + dy, top + dy + 0.18, -0.05, out, 2.0)
        oriented_box(plaster_key, axis, pos, facing, r0 - ext, r1 + ext, top + 0.52, top + 1.4, -0.3, 0.02, 4.0)
        oriented_box("sill", axis, pos, facing, r0 - ext, r1 + ext, top + 1.4, top + 1.46, -0.34, 0.06)
    if frame:
        # Exposed frame: board-formed concrete columns over the full height and the slab edges at every floor.
        for c in frame_columns(x0, x1, z0, z1, bays_front):
            box("column", (c[0], plinth, c[1]), (c[2], top + (0.3 if c[4] else 0), c[3]), 1.5)
        for f in range(1, floors + 1):
            fy = ground_h + (f - 1) * floor_h
            y0, y1 = fy - 0.2, fy + (0.3 if f == floors else 0.2)
            box("column", (x0 - 0.15, y0, z1 - 0.4), (x1 + 0.15, y1, z1 + 0.15), 1.5)
            box("column", (x0 - 0.15, y0, z0 - 0.15), (x1 + 0.15, y1, z0 + 0.4), 1.5)
            box("column", (x1 - 0.4, y0, z0 + 0.4), (x1 + 0.15, y1, z1 - 0.4), 1.5)
            box("column", (x0 - 0.15, y0, z0 + 0.4), (x0 + 0.4, y1, z1 - 0.4), 1.5)
    # floor slabs, interiors, roof
    for f in range(floors):
        fy = plinth if f == 0 else ground_h + (f - 1) * floor_h
        box("concrete", (x0 + t, fy - 0.25, z0 + t), (x1 - t, fy, z1 - t), 3.0)
        box("parquet", (x0 + t, fy, z0 + t), (x1 - t, fy + 0.02, z1 - t), 3.0)
    box("roof", (x0 + 0.3, top, z0 + 0.3), (x1 - 0.3, top + 0.5, z1 - 0.3), 3.0)
    if hero:
        # Interior behind the front facade: back wall and partitions every two bays, ceilings.
        depth = 5.0
        box("wallpaper", (x0 + t, plinth, z1 - t - depth - 0.15), (x1 - t, top, z1 - t - depth), 3.0)
        bay = (x1 - x0) / bays_front
        for b in range(2, bays_front, 2):
            xb = x0 + bay * b
            box("wallpaper", (xb - 0.06, plinth, z1 - t - depth), (xb + 0.06, top, z1 - t), 3.0)
        for f in range(1, floors):
            fy = ground_h + (f - 1) * floor_h
            box("ceiling", (x0 + t, fy - 0.26, z1 - t - depth), (x1 - t, fy - 0.25, z1 - t), 3.0)
        # Ground-floor shops: lit ceiling panels, wall shelving with stock, a counter per shop.
        srng = np.random.default_rng(seed + 7)
        for b in range(bays_front):
            if b == bays_front // 2:
                continue
            c = x0 + bay * (b + 0.5)
            zb = z1 - t - depth + 0.16
            for k in range(3):
                zl = z1 - t - 1.0 - k * 1.5
                box("shoplight", (c - 0.9, ground_h - 0.27, zl - 0.3), (c + 0.9, ground_h - 0.25, zl + 0.3), 1.0)
            for row in range(4):
                ys = plinth + 0.4 + row * 0.62
                box("shelf", (c - 1.25, ys, zb), (c + 1.25, ys + 0.03, zb + 0.45), 1.0)
                xk = c - 1.2
                while xk < c + 1.15:
                    w = float(srng.uniform(0.12, 0.3))
                    h = float(srng.uniform(0.18, 0.5))
                    box(f"stock{int(srng.integers(0, 5))}", (xk, ys + 0.03, zb + 0.05), (min(xk + w, c + 1.2), ys + 0.03 + h, zb + 0.38), 1.0)
                    xk += w + float(srng.uniform(0.02, 0.08))
            box("door", (c - 0.8, plinth, z1 - t - 2.6), (c + 0.4, plinth + 1.0, z1 - t - 2.0), 1.0)
            box("concrete", (c - 0.82, plinth + 1.0, z1 - t - 2.62), (c + 0.42, plinth + 1.04, z1 - t - 1.98), 1.0)
        # Balconies on two bay columns of the front.
        for b in (1, bays_front - 2):
            c = x0 + bay * (b + 0.5)
            for f in range(2, floors):
                fy = ground_h + (f - 1) * floor_h
                box("concrete", (c - 1.4, fy - 0.2, z1), (c + 1.4, fy, z1 + 1.25), 2.0)
                box("concrete", (c - 1.4, fy, z1 + 1.17), (c + 1.4, fy + 1.0, z1 + 1.25), 2.0)
                box("concrete", (c - 1.4, fy, z1), (c - 1.32, fy + 1.0, z1 + 1.25), 2.0)
                box("concrete", (c + 1.32, fy, z1), (c + 1.4, fy + 1.0, z1 + 1.25), 2.0)
                box("steel", (c - 1.42, fy + 1.0, z1), (c + 1.42, fy + 1.06, z1 + 1.29), 1.0)
        # Rooftop: lift room and air units; drainpipes at the front corners.
        box(plaster_key, (x0 + 3, top + 0.5, z0 + 4), (x0 + 6.5, top + 3.2, z0 + 8), 4.0)
        for k in range(3):
            box("steel", (x1 - 4 + k * 1.1, top + 0.5, z0 + 2), (x1 - 3.2 + k * 1.1, top + 1.3, z0 + 2.9), 1.0)
        for xp in (x0 + 0.25, x1 - 0.25):
            cylinder("steel", (xp, 0.1, z1 + 0.12), (xp, top + 0.4, z1 + 0.12), 0.06, 10)


# ----------------------------------------------------------------------------------- street, car


def street():
    box("paving", (-70, 0, 0), (70, 0.15, 3.85), 2.4)
    box("granite", (-70, 0, 3.85), (70, 0.15, 4.05), 1.0)
    box("asphalt", (-70, -0.05, 4.05), (70, 0.0, 12.5), 6.0)
    box("granite", (-70, 0, 12.5), (70, 0.15, 12.7), 1.0)
    box("paving", (-70, 0, 12.7), (70, 0.15, 17), 2.4)
    box("grass", (-70, -0.05, 17), (70, 0.1, 40), 4.0)
    box("grass", (-70, -0.05, -40), (70, 0.1, 0), 4.0)
    for k in range(-24, 24):  # centre line dashes
        box("paint", (k * 3.0, 0.0, 8.2), (k * 3.0 + 1.5, 0.004, 8.32), 1.0)
    for k in range(-24, 24):  # parking edge line
        box("paint", (k * 1.0, 0.0, 6.35), (k * 1.0 + 1.0, 0.004, 6.45), 1.0)
    for xl in (-13, 13):  # street lamps
        cylinder("steel", (xl, 0.15, 3.4), (xl, 7.5, 3.4), 0.09, 12)
        cylinder("steel", (xl, 7.4, 3.4), (xl, 7.4, 5.2), 0.05, 8)
        box("steel", (xl - 0.25, 7.25, 5.0), (xl + 0.25, 7.4, 5.7), 1.0)
        box("lamp", (xl - 0.2, 7.22, 5.05), (xl + 0.2, 7.25, 5.65), 1.0)


def car(cx, cz, yaw_flip=False):
    """Sedan along X: lofted body with tumblehome greenhouse, wheel arches, lathed wheels."""
    L, half = 4.65, 2.325
    xs = np.linspace(-half, half, 61)
    wheel_x = (-1.38, 1.42)
    def width(x):
        u = abs(x) / half
        return 0.9 * max(0.0, 1 - u ** 7) ** 0.22
    def belt(x):
        if x < -0.85:
            return 0.72 + 0.26 * (1 - ((x + 0.85) / (half - 0.85)) ** 2) if x > -half else 0.72
        if x > 1.6:
            return 0.98 - 0.12 * ((x - 1.6) / (half - 1.6)) ** 2
        return 0.98
    def roof(x):
        if -0.75 <= x <= 1.65:
            if x < 0.05:
                s = (x + 0.75) / 0.8
                return belt(x) + (1.44 - belt(x)) * math.sin(s * math.pi / 2)
            if x <= 0.95:
                return 1.44 + 0.02 * math.sin((x - 0.05) / 0.9 * math.pi)
            s = (x - 0.95) / 0.7
            return 1.44 - (1.44 - belt(x)) * s ** 1.4
        return belt(x)
    def bottom(x):
        b = 0.3 + 0.12 * max(0.0, (abs(x) - (half - 0.4)) / 0.4)
        for wx in wheel_x:
            d = abs(x - wx)
            if d < 0.43:
                b = max(b, 0.3 + math.sqrt(0.43 ** 2 - d * d) * 0.95)
        return b
    sections = []
    for x in xs:
        w, yb, yt, yr = width(x), bottom(x), belt(x), roof(x)
        pts = []
        # lower side: bottom edge -> belt with a slight bulge
        for k in range(7):
            s = k / 6
            y = yb + (yt - yb) * s
            pts.append((w * (0.93 + 0.07 * math.sin(s * math.pi)), y))
        if yr > yt + 0.02:  # greenhouse with tumblehome and a rounded roof
            for k in range(1, 6):
                s = k / 5
                pts.append((w * (0.93 - 0.2 * s), yt + (yr - 0.05 - yt) * s))
            for k in range(1, 6):
                a = k / 5 * math.pi / 2
                pts.append((w * 0.73 * math.cos(a), yr - 0.05 + 0.05 * math.sin(a)))
        else:  # hood / boot deck, gently crowned
            for k in range(1, 6):
                a = k / 5 * math.pi / 2
                pts.append((w * 0.93 * math.cos(a), yt + 0.04 * math.sin(a)))
        full = [(-z, y) for z, y in reversed(pts)] + pts[1:]
        bottom_pts = [(z, yb) for z in np.linspace(full[-1][0], full[0][0], 5)[1:-1]]
        sections.append((x, full + bottom_pts))
    # Resample every section to the same count by arc length.
    def resample(pts, n):
        p = np.array(pts + [pts[0]])
        seg = np.linalg.norm(np.diff(p, axis=0), axis=1)
        cum = np.concatenate([[0], np.cumsum(seg)])
        ts = np.linspace(0, cum[-1], n, endpoint=False)
        return np.stack([np.interp(ts, cum, p[:, 0]), np.interp(ts, cum, p[:, 1])], 1)
    N = 72
    rings = [resample(pts, N) for _, pts in sections]
    # Align ring starts (top centre) so the loft does not twist.
    for k, r in enumerate(rings):
        i = int(np.argmax(r[:, 1] - np.abs(r[:, 0]) * 2))
        rings[k] = np.roll(r, -i, axis=0)
    P = np.array([[[x, y, z] for z, y in ring] for (x, _), ring in zip(sections, rings)])  # [stations, N, 3]
    if yaw_flip:
        P[..., 0] *= -1
    P[..., 0] += cx
    P[..., 2] += cz
    # smooth normals
    dS = np.gradient(P, axis=0)
    dR = (np.roll(P, -1, axis=1) - np.roll(P, 1, axis=1)) / 2
    Nn = np.cross(dR, dS)
    centre = P.mean(axis=1, keepdims=True)
    flip = (Nn * (P - centre)).sum(-1) < 0
    Nn[flip] *= -1
    Nn /= np.maximum(np.linalg.norm(Nn, axis=-1, keepdims=True), 1e-9)
    for si in range(len(xs) - 1):
        for k in range(N):
            k1 = (k + 1) % N
            quad = [P[si, k], P[si + 1, k], P[si + 1, k1], P[si, k1]]
            nq = [Nn[si, k], Nn[si + 1, k], Nn[si + 1, k1], Nn[si, k1]]
            cy = sum(q[1] for q in quad) / 4
            xloc = abs((quad[0][0] + quad[2][0]) / 2 - cx) * (1 if not yaw_flip else 1)
            xl = (quad[0][0] + quad[2][0]) / 2 - cx
            if yaw_flip:
                xl = -xl
            zl = abs((quad[0][2] + quad[2][2]) / 2 - cz)
            key = "carpaint"
            if roof(xl) > belt(xl) + 0.05 and belt(xl) + 0.04 < cy < roof(xl) - 0.07:
                key = "carglass"
            if cy < bottom(xl) + 0.02 and zl < 0.85:
                key = "rubber"
            del xloc
            m = mesh(key)
            base = len(m.p)
            for q, n in zip(quad, nq):
                m.p.append(q.tolist()); m.n.append(n.tolist()); m.uv.append([q[0] * 0.5, q[1] * 0.5])
            m.i += [base, base + 1, base + 2, base, base + 2, base + 3]
    # end caps
    for si, s in ((0, -1), (len(xs) - 1, 1)):
        c = P[si].mean(axis=0)
        m = mesh("carpaint")
        for k in range(N):
            a, b = P[si, k], P[si, (k + 1) % N]
            m.tri(c.tolist(), a.tolist(), b.tolist(), [s * (-1 if yaw_flip else 1), 0, 0], (0, 0), (0, 0), (0, 0))
    sx = -1 if yaw_flip else 1
    # wheels: tyre (lathe) + rim
    for wx in wheel_x:
        for side in (-1, 1):
            centre = (cx + sx * wx, 0.33, cz + side * 0.78)
            tyre = [(0.24, -0.11), (0.29, -0.12), (0.325, -0.1), (0.335, -0.05), (0.335, 0.05), (0.325, 0.1), (0.29, 0.12), (0.24, 0.11)]
            lathe("tyre", centre, (0, 0, side), tyre, 36)
            rim = [(0.0, 0.07), (0.06, 0.075), (0.2, 0.06), (0.235, 0.09), (0.245, 0.06), (0.24, -0.05)]
            lathe("rim", centre, (0, 0, side), rim, 36)
            for k in range(5):  # spokes
                a = 2 * math.pi * k / 5
                p0 = (centre[0] + math.cos(a) * 0.05, centre[1] + math.sin(a) * 0.05, centre[2] + side * 0.085)
                p1 = (centre[0] + math.cos(a) * 0.21, centre[1] + math.sin(a) * 0.21, centre[2] + side * 0.075)
                cylinder("rim", p0, p1, 0.022, 6)
    # lights, mirrors, plates
    fx, bx = cx - sx * (half - 0.02), cx + sx * (half - 0.02)
    for side in (-1, 1):
        box("headlight", (min(fx, fx + sx * 0.06), 0.74, cz + side * 0.62 - 0.17), (max(fx, fx + sx * 0.06), 0.84, cz + side * 0.62 + 0.17))
        box("taillight", (min(bx, bx - sx * 0.06), 0.8, cz + side * 0.6 - 0.2), (max(bx, bx - sx * 0.06), 0.9, cz + side * 0.6 + 0.2))
        mx = cx + sx * (-0.62)
        box("carpaint", (mx - 0.08, 1.0, cz + side * 0.86), (mx + 0.08, 1.12, cz + side * 1.02))
    box("plate", (min(fx, fx - sx * 0.02) , 0.42, cz - 0.26), (max(fx, fx - sx * 0.02), 0.53, cz + 0.26))


# ----------------------------------------------------------------------------------- glTF


def build():
    textures_made = {
        "plaster": plaster("plaster", (0.98, 0.9, 0.76)),
        "plaster2": plaster("plaster2", (0.85, 0.86, 0.88)),
        "plaster3": plaster("plaster3", (0.95, 0.78, 0.66)),
        "rustic": rustication(), "asphalt": asphalt(), "paving": paving(), "granite": granite(),
        "concrete": concrete(), "fracture": fracture(), "board": board_concrete(), "wallpaper": wallpaper(), "parquet": parquet(), "tread": tread(),
    }
    images, textures = [], []

    def tex(uri):
        if uri not in images:
            images.append(uri); textures.append({"source": len(images) - 1, "sampler": 0})
        return {"index": images.index(uri)}
    materials, index = [], {}

    def mat(key, color, metal, rough, tset=None, nscale=1.0, alpha=1.0, blend=False, emissive=None, strength=None):
        m = {"name": key, "pbrMetallicRoughness": {"baseColorFactor": list(color) + [alpha], "metallicFactor": metal,
                                                    "roughnessFactor": rough}}
        if tset:
            a, o, n = textures_made[tset]
            m["pbrMetallicRoughness"]["baseColorTexture"] = tex(a)
            m["pbrMetallicRoughness"]["metallicRoughnessTexture"] = tex(o)
            m["normalTexture"] = dict(tex(n), scale=nscale)
        if blend:
            m["alphaMode"] = "BLEND"
        if emissive:
            m["emissiveFactor"] = emissive
            if strength:
                m["extensions"] = {"KHR_materials_emissive_strength": {"emissiveStrength": strength}}
        materials.append(m)
        index[key] = len(materials) - 1
    for k in ("plaster", "plaster2", "plaster3"):
        mat(k, (1, 1, 1), 0, 1, k, 0.6)
        mat(k + "_trim", (1.08, 1.08, 1.08), 0, 1, k, 0.4)
    mat("rustic", (1, 1, 1), 0, 1, "rustic", 1.0)
    mat("asphalt", (1, 1, 1), 0, 1, "asphalt", 0.8)
    mat("paving", (1, 1, 1), 0, 1, "paving", 0.8)
    mat("granite", (1, 1, 1), 0, 1, "granite", 0.5)
    mat("concrete", (1, 1, 1), 0, 1, "concrete", 0.7)
    mat("roof", (0.35, 0.35, 0.36), 0, 1, "concrete", 0.7)
    mat("wallpaper", (1, 1, 1), 0, 1, "wallpaper", 0.3)
    mat("parquet", (1, 1, 1), 0, 1, "parquet", 0.6)
    mat("ceiling", (0.85, 0.85, 0.83), 0, 0.9)
    mat("frame", (0.86, 0.86, 0.84), 0, 0.35)
    mat("sill", (0.42, 0.43, 0.44), 0.6, 0.45)
    mat("glass", (0.03, 0.04, 0.05), 0, 0.02, alpha=0.4, blend=True)
    mat("door", (0.16, 0.09, 0.05), 0, 0.5)
    mat("steel", (0.55, 0.56, 0.58), 1, 0.4)
    mat("paint", (0.85, 0.85, 0.82), 0, 0.6)
    mat("grass", (0.11, 0.17, 0.06), 0, 0.95, "concrete", 1.5)
    mat("lamp", (1, 0.95, 0.85), 0, 0.5, emissive=[1, 0.9, 0.75], strength=2)
    mat("shoplight", (1, 0.97, 0.9), 0, 0.5, emissive=[1, 0.95, 0.85], strength=6)
    mat("shelf", (0.55, 0.55, 0.56), 0.6, 0.4)
    for k, col in enumerate([(0.55, 0.12, 0.1), (0.12, 0.3, 0.5), (0.75, 0.62, 0.3), (0.2, 0.42, 0.22), (0.8, 0.8, 0.76)]):
        mat(f"stock{k}", col, 0, 0.55)
    for c, col in enumerate([(0.55, 0.12, 0.1), (0.75, 0.68, 0.52), (0.18, 0.28, 0.42)]):
        mat(f"curtain{c}", col, 0, 0.95)
    mat("carpaint", (0.32, 0.02, 0.02), 0.5, 0.2)
    mat("carglass", (0.02, 0.025, 0.03), 0, 0.04, alpha=0.8, blend=True)
    mat("rubber", (0.03, 0.03, 0.03), 0, 0.8)
    mat("tyre", (1, 1, 1), 0, 1, "tread", 0.8)
    mat("rim", (0.8, 0.8, 0.82), 1, 0.25)
    mat("headlight", (0.9, 0.92, 0.95), 0, 0.05, emissive=[0.6, 0.6, 0.55], strength=1)
    mat("taillight", (0.5, 0.02, 0.02), 0, 0.1, emissive=[0.4, 0.0, 0.0], strength=1)
    mat("plate", (0.9, 0.9, 0.88), 0.2, 0.4)
    mat("fracture", (1, 1, 1), 0, 1, "fracture", 1.0)
    mat("column", (1, 1, 1), 0, 1, "board", 0.8)
    mat("rebar", (0.23, 0.15, 0.1), 0.7, 0.75)

    # Scene: hero building, neighbours, street, car.
    global CAPTURE
    hero = []
    CAPTURE = hero if SHATTER else None
    building(-9, 9, -12, 0, 8, 4.2, 3.1, 6, 4, "plaster", True, 1, frame=FRAME)
    CAPTURE = None
    if SHATTER:
        (OUT / "hero_solids.json").write_text(json.dumps(hero))
        (OUT / "layout.json").write_text(json.dumps(LAYOUT, indent=2))
    building(-31, -12, -12, 0, 6, 4.0, 3.0, 6, 4, "plaster2", False, 2)
    building(12, 30, -12, 0, 7, 4.0, 3.05, 6, 4, "plaster3", False, 3)
    street()
    if not (OUT / "car.glb").exists():  # fetch_street_car.py supplies a detailed car; this is the fallback
        car(2.4, 5.25)

    blob = bytearray(); views, accessors, meshes, nodes = [], [], [], []

    def push(data, count, typ, ctype, target, minmax=None):
        while len(blob) % 4:
            blob.append(0)
        off = len(blob); blob.extend(data)
        views.append({"buffer": 0, "byteOffset": off, "byteLength": len(data), "target": target})
        acc = {"bufferView": len(views) - 1, "componentType": ctype, "count": count, "type": typ}
        if minmax:
            acc["min"], acc["max"] = minmax
        accessors.append(acc)
        return len(accessors) - 1
    total = 0
    for key, m in MESHES.items():
        if not m.i:
            continue
        p = np.array(m.p, np.float32); n = np.array(m.n, np.float32); uv = np.array(m.uv, np.float32)
        n /= np.maximum(np.linalg.norm(n, axis=1, keepdims=True), 1e-9)
        idx = np.array(m.i, np.uint32).reshape(-1, 3)
        face = np.cross(p[idx[:, 1]] - p[idx[:, 0]], p[idx[:, 2]] - p[idx[:, 0]])
        flip = (face * (n[idx[:, 0]] + n[idx[:, 1]] + n[idx[:, 2]])).sum(1) < 0
        idx[flip] = idx[flip][:, [0, 2, 1]]
        idx = idx.reshape(-1)
        pa = push(p.tobytes(), len(p), "VEC3", 5126, 34962, (p.min(0).tolist(), p.max(0).tolist()))
        na = push(n.tobytes(), len(n), "VEC3", 5126, 34962)
        ua = push(uv.tobytes(), len(uv), "VEC2", 5126, 34962)
        ia = push(idx.tobytes(), len(idx), "SCALAR", 5125, 34963)
        meshes.append({"name": key, "primitives": [{"attributes": {"POSITION": pa, "NORMAL": na, "TEXCOORD_0": ua},
                                                     "indices": ia, "material": index[key]}]})
        nodes.append({"name": key, "mesh": len(meshes) - 1})
        total += m.triangles
    (OUT / "street.bin").write_bytes(bytes(blob))
    gltf = {"asset": {"version": "2.0", "generator": "AIVERSE tools/renderbench/shatter_street.py"},
            "extensionsUsed": ["KHR_materials_emissive_strength"],
            "scene": 0, "scenes": [{"nodes": list(range(len(nodes)))}], "nodes": nodes, "meshes": meshes,
            "materials": materials, "images": [{"uri": u} for u in images], "textures": textures,
            "samplers": [{"magFilter": 9729, "minFilter": 9987, "wrapS": 10497, "wrapT": 10497}],
            "buffers": [{"uri": "street.bin", "byteLength": len(blob)}], "bufferViews": views, "accessors": accessors}
    (OUT / "street.gltf").write_text(json.dumps(gltf))
    (OUT / "materials.json").write_text(json.dumps({"materials": materials, "images": images, "textures": textures,
                                                    "index": index}))
    return total


# The hero building and the first car as the SHATTER simulation sees them (examples/destruction/building_demo.cpp
# --layout). Car: CarConcept, yaw 90 so its length runs along X; the box covers the mirrors.
CAR_AT = [2.4, 0.16, 5.3]
LAYOUT = {"building": {"x0": -9, "x1": 9, "z0": -12, "z1": 0, "plinth": 0.45, "groundTop": 4.2, "floorHeight": 3.1,
                       "floors": 8, "wall": 0.4},
          "car": {"x": 2.64, "z": 5.3, "length": 4.4, "width": 2.75, "height": 1.32},
          "carModel": {"path": "car.glb", "translation": CAR_AT, "yawDegrees": 90}}
if FRAME:
    # 6 Voronoi pieces per split, a burst of 8 shots per column; "shootColumns": [i, ...] (front columns left to
    # right) picks which columns the player cuts (default all): one column drops only the bay over it.
    LAYOUT["frame"] = {"columns": frame_columns(-9, 9, -12, 0, 6), "slabX": [-6, -3, 0, 3, 6], "slabZ": [-6], "openGround": True,
                       "pieces": 6, "burst": 8}
    if SHOOT is not None:
        LAYOUT["frame"]["shootColumns"] = SHOOT
    # Coherent fall: little scatter and spin, so the frame pancakes floor by floor instead of bursting into panels.
    LAYOUT["debris"] = {"scatter": 0.5, "tumble": 128, "splitOnImpact": 3, "maxBodies": 16384}

CAMERAS = [
    {"name": "Street", "eye": [-7.0, 1.7, 15.8], "target": [0.5, 10.5, -3.0], "fovYDegrees": 72},
    {"name": "Car", "eye": [-1.5, 1.6, 10.5], "target": [2.4, 0.9, 5.2], "fovYDegrees": 50},
    {"name": "Facade", "eye": [4.0, 1.7, 14.0], "target": [-2.0, 6.0, 0.0], "fovYDegrees": 55},
]
SUN = [-0.45, 0.62, 0.64]


def recipe(triangles):
    return {
        "id": "aiverse-shatter-street-v1",
        "model": "street.gltf",
        "width": 1920, "height": 1080,
        "fovYDegrees": 62, "near": 0.05, "far": 900,
        "sunDirection": SUN, "sunColor": [1.0, 0.92, 0.8], "sunIntensity": 2.4,
        "skyColor": [0.3, 0.37, 0.48], "groundColor": [0.12, 0.11, 0.1],
        "fogDensity": 0.002, "fogColor": [0.62, 0.7, 0.8],
        "cameras": CAMERAS,
        "dynamicGI": {"backend": "cpu", "origin": [-34, 0.2, -14], "dimensions": [24, 6, 12], "spacing": 3.0,
                      "samples": 32, "distance": 60, "cascades": 1, "scroll": False, "cpuBudgetMs": 6,
                      "sunDirection": SUN, "sunColor": [1.0, 0.92, 0.8], "sunIntensity": 2.6,
                      "skyColor": [0.42, 0.52, 0.66], "skyIntensity": 0.8},
        "look": {"shadowSoftness": 0.35, "shadowMapSize": 4096},
        "postfx": {
            "hdr": "on",
            "physicalSky": {"enabled": True, "clouds": True, "godRays": False, "cloudBase": 1500, "cloudThickness": 1200,
                            "cloudScale": 2400, "coverage": 0.45, "extinction": 0.003, "haze": 0.00002, "windX": 6, "windZ": 2},
            "effects": [
                {"type": "ambientOcclusion", "radius": 0.8, "intensity": 1.1, "power": 1.5},
                {"type": "screenSpaceReflections", "maxDistance": 30, "steps": 48, "thickness": 0.2,
                 "minNormalY": -1.0, "intensity": 1.0, "edgeFade": 0.12, "roughness": 0.4},
                {"type": "bloom", "threshold": 1.2, "intensity": 0.18},
                {"type": "temporalResolve", "minQuality": "high", "historyWeight": 0.88},
                {"type": "colorGrade", "contrast": 1.18, "saturation": 1.08, "temperature": 0.03},
                {"type": "vignette", "intensity": 0.25},
                {"type": "smaa"}
            ]
        },
        "materialQuality": "high",
        "models": ([{"path": "car.glb", "instances": ([] if SHATTER else [{"translation": CAR_AT, "yawDegrees": 90}]) + [{"translation": [-8.2, 0.16, 5.3], "yawDegrees": 90}]}]
                   if (OUT / "car.glb").exists() else []),
        "autoExposureEnabled": False
    }


if __name__ == "__main__":
    OUT.mkdir(parents=True, exist_ok=True)
    tris = build()
    (OUT / "scene.json").write_text(json.dumps(recipe(tris), indent=2))
    print(f"shatter street: {tris} triangles -> {OUT}")
