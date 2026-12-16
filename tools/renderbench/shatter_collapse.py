#!/usr/bin/env python3
"""Build the photoreal SHATTER collapse for renderbench from a simulation export.

The street scene (tools/renderbench/shatter_street.py <dir> --shatter) leaves the hero building and the first car out
of street.gltf and writes their real geometry: hero_solids.json (every box of the building, with its material) and
car.glb (tools/renderbench/fetch_street_car.py). The SHATTER demo (examples/destruction/building_demo.cpp --layout
<dir>/layout.json --export <dir>/export.json) runs the destruction for the same building and car and exports, per
drawn chunk, its cell (planes) and parent, and per tick the pose of every chunk and the player's view.

This script cuts the real geometry into those cells: a chunk's piece of every box it holds (the outer faces keep
their material and world UVs, the new faces are broken concrete with rebar where they cut a wall or a slab; glass
breaks into its own shards), and the car's triangles clipped to the car's cells. Every chunk becomes a glTF node
animated by the simulation (translation and rotation per tick, scale 0 before it exists and after it breaks).

Usage: python3 shatter_collapse.py <dir>
Writes collapse_building.gltf/.bin (more models collapse_building_2.gltf ... when the building is over the GI
chunk cap of 1M triangles per model), collapse_car.glb, tour.json (first-person camera from the export) and
scene_collapse.json (scene.json plus the animated models).

GPU-TWIN: exempt - offline content tool; the simulation it replays runs the twinned SHATTER kernels.
"""
import json
import math
import struct
import sys
from pathlib import Path

import numpy as np

DIR = Path(sys.argv[1] if len(sys.argv) > 1 else ".")
RNG = np.random.default_rng(42)
CONCRETE_KEYS = {"column", "plaster", "plaster_trim", "rustic", "concrete", "roof", "granite", "wallpaper"}  # break as concrete
REBAR_KEYS = {"column", "plaster", "plaster_trim", "rustic", "concrete", "roof"}
EPS = 1e-6

# ----------------------------------------------------------------------------------- convex polyhedra


class Poly:
    """Convex polyhedron: faces as (loop Nx3, normal, key, cut). cut faces are fracture surfaces."""

    def __init__(self, faces, key):
        self.faces, self.key = faces, key

    @staticmethod
    def box(key, lo, hi, tile, cut_sides=()):
        x0, y0, z0 = lo
        x1, y1, z1 = hi
        q = [((x1, y0, z1), (x1, y0, z0), (x1, y1, z0), (x1, y1, z1), (1, 0, 0)),
             ((x0, y0, z0), (x0, y0, z1), (x0, y1, z1), (x0, y1, z0), (-1, 0, 0)),
             ((x0, y1, z1), (x1, y1, z1), (x1, y1, z0), (x0, y1, z0), (0, 1, 0)),
             ((x0, y0, z0), (x1, y0, z0), (x1, y0, z1), (x0, y0, z1), (0, -1, 0)),
             ((x0, y0, z1), (x1, y0, z1), (x1, y1, z1), (x0, y1, z1), (0, 0, 1)),
             ((x1, y0, z0), (x0, y0, z0), (x0, y1, z0), (x1, y1, z0), (0, 0, -1))]
        faces = []
        for k, (a, b, c, d, n) in enumerate(q):
            faces.append([np.array([a, b, c, d], float), np.array(n, float), k in cut_sides])
        p = Poly(faces, key)
        p.tile = tile
        return p

    def clip(self, n, d):
        """Keep n.p <= d. Returns False when nothing is left."""
        n = np.asarray(n, float)
        out, cap = [], []
        for loop, normal, cut in self.faces:
            s = loop @ n - d
            if (s <= EPS).all():
                out.append([loop, normal, cut])
                if (np.abs(s) <= EPS).sum() >= 2:
                    cap += [loop[i] for i in range(len(loop)) if abs(s[i]) <= EPS]
                continue
            if (s >= -EPS).all():
                cap += [loop[i] for i in range(len(loop)) if abs(s[i]) <= EPS]
                continue
            new = []
            m = len(loop)
            for i in range(m):
                a, b, sa, sb = loop[i], loop[(i + 1) % m], s[i], s[(i + 1) % m]
                if sa <= EPS:
                    new.append(a)
                    if abs(sa) <= EPS:
                        cap.append(a)
                if (sa < -EPS and sb > EPS) or (sa > EPS and sb < -EPS):
                    t = sa / (sa - sb)
                    pnt = a + (b - a) * t
                    new.append(pnt)
                    cap.append(pnt)
            if len(new) >= 3:
                out.append([np.array(new), normal, cut])
        if len(out) < 3:
            return False
        if len(cap) >= 3:
            pts = np.unique(np.round(np.array(cap), 7), axis=0)
            if len(pts) >= 3:
                c = pts.mean(0)
                u = pts[0] - c
                if np.linalg.norm(u) < 1e-9:
                    u = pts[1] - c
                u /= np.linalg.norm(u)
                v = np.cross(n, u)
                ang = np.arctan2((pts - c) @ v, (pts - c) @ u)
                loop = pts[np.argsort(ang)]
                if abs(np.linalg.norm(np.cross(loop[1] - loop[0], loop[2] - loop[0]))) > 1e-12 or len(loop) > 3:
                    out = [f for f in out if not (np.allclose(f[1], n, atol=1e-6) and (np.abs(f[0] @ n - d) < 1e-5).all())]
                    out.append([loop, n / np.linalg.norm(n), True])
        self.faces = out
        return len(out) >= 4 and self.volume() > 1e-9

    def volume(self):
        v = 0.0
        for loop, n, _ in self.faces:
            for k in range(1, len(loop) - 1):
                v += np.dot(loop[0], np.cross(loop[k], loop[k + 1])) / 6
        return abs(v)

    def copy(self):
        p = Poly([[f[0].copy(), f[1], f[2]] for f in self.faces], self.key)
        p.tile = getattr(self, "tile", 1.0)
        return p


def planar_uv(p, n, tile):
    t = 1.0 / tile
    a = int(np.argmax(np.abs(n)))
    s = 1 if n[a] > 0 else -1
    if a == 0:
        return np.stack([-s * p[:, 2], -p[:, 1]], 1) * t
    if a == 1:
        return np.stack([p[:, 0], p[:, 2]], 1) * t
    return np.stack([s * p[:, 0], -p[:, 1]], 1) * t


class Sink:
    """Triangles per material key: positions, normals, uvs."""

    def __init__(self):
        self.parts = {}

    def add(self, key, p, n, uv):
        e = self.parts.setdefault(key, ([], [], []))
        e[0].append(p); e[1].append(n); e[2].append(uv)

    def polygon(self, key, loop, n, uv):
        if len(loop) < 3:
            return
        idx = np.array([[0, k, k + 1] for k in range(1, len(loop) - 1)]).reshape(-1)
        self.add(key, loop[idx], np.repeat(n[None], len(idx), 0), uv[idx])

    def empty(self):
        return not self.parts


def cut_key(key):
    return "fracture" if key in CONCRETE_KEYS else key


def emit_poly(sink, poly, shrink_to=None, rebar=False):
    for loop, n, cut in poly.faces:
        pts = loop
        if shrink_to is not None:
            d = pts - shrink_to
            ln = np.linalg.norm(d, axis=1, keepdims=True)
            f = np.where(ln > 0.03, (ln - 0.01) / np.maximum(ln, 1e-9), 0.7)
            pts = shrink_to + d * f
        key = cut_key(poly.key) if cut else poly.key
        tile = 0.7 if cut and key == "fracture" else poly.tile
        sink.polygon(key, pts, n, planar_uv(pts, n, tile))
        if cut and rebar and poly.key in REBAR_KEYS and np.abs(n).max() < 0.999:
            rebars(sink, pts, n)


def rebars(sink, loop, n):
    """Bent reinforcement stubs sticking out of a broken concrete face (12 mm bars, 20 cm grid)."""
    c = loop.mean(0)
    u = loop[0] - c
    u /= max(np.linalg.norm(u), 1e-9)
    v = np.cross(n, u)
    uv = np.stack([(loop - c) @ u, (loop - c) @ v], 1)
    lo, hi = uv.min(0), uv.max(0)
    for a in np.arange(lo[0] + 0.1, hi[0], 0.2):
        for b in np.arange(lo[1] + 0.1, hi[1], 0.2):
            if RNG.random() > 0.55 or not inside2d(uv, (a, b)):
                continue
            base = c + u * a + v * b - n * 0.03
            length = RNG.uniform(0.06, 0.35)
            bend = n + (RNG.normal(size=3) * 0.45)
            bend /= np.linalg.norm(bend)
            mid = base + n * (length * 0.5 + 0.03)
            bar(sink, base, mid, 0.006)
            bar(sink, mid, mid + bend * length * 0.5, 0.006)


def inside2d(poly, p):
    s = None
    for i in range(len(poly)):
        a, b = poly[i], poly[(i + 1) % len(poly)]
        c = (b[0] - a[0]) * (p[1] - a[1]) - (b[1] - a[1]) * (p[0] - a[0])
        if abs(c) < 1e-12:
            continue
        if s is None:
            s = c > 0
        elif (c > 0) != s:
            return False
    return True


def bar(sink, a, b, r, seg=6):
    w = b - a
    ln = np.linalg.norm(w)
    if ln < 1e-4:
        return
    w /= ln
    h = np.array([0, 1, 0]) if abs(w[1]) < 0.9 else np.array([1, 0, 0])
    u = np.cross(h, w); u /= np.linalg.norm(u)
    v = np.cross(w, u)
    for k in range(seg):
        t0, t1 = 2 * math.pi * k / seg, 2 * math.pi * (k + 1) / seg
        d0, d1 = u * math.cos(t0) + v * math.sin(t0), u * math.cos(t1) + v * math.sin(t1)
        quad = np.array([a + d0 * r, a + d1 * r, b + d1 * r, b + d0 * r])
        nn = (d0 + d1) / np.linalg.norm(d0 + d1)
        sink.polygon("rebar", quad, nn, np.array([[0, 0], [1, 0], [1, ln], [0, ln]], float))

# ----------------------------------------------------------------------------------- inputs


def load_export():
    ex = json.loads((DIR / "export.json").read_text())
    return ex


def region_grid(regions):
    xs, ys, zs = set(), set(), set()
    for r in regions:
        if r["car"]:
            continue
        for v, s in ((0, xs), (1, ys), (2, zs)):
            s.add(round(r["lo"][v], 6)); s.add(round(r["hi"][v], 6))
    return [np.array(sorted(s)) for s in (xs, ys, zs)]


def split_solids(solids, regions):
    """Cut every building box along the region boundaries: each part lies in at most one region. Parts outside every
    region (balconies, interior walls, shelves, parapet tops) ride on the nearest region, preferring the one below."""
    grid = region_grid(regions)
    boxes = [(i, np.array(r["lo"]), np.array(r["hi"])) for i, r in enumerate(regions) if not r["car"]]
    owned = {i: [] for i, _, _ in boxes}
    riders = {i: [] for i, _, _ in boxes}
    los = np.array([b[1] for b in boxes]); his = np.array([b[2] for b in boxes]); ids = [b[0] for b in boxes]
    for key, lo, hi, tile in solids:
        lo, hi = np.array(lo), np.array(hi)
        cuts = [[lo[a]] + [c for c in grid[a] if lo[a] + 1e-4 < c < hi[a] - 1e-4] + [hi[a]] for a in range(3)]
        for i in range(len(cuts[0]) - 1):
            for j in range(len(cuts[1]) - 1):
                for k in range(len(cuts[2]) - 1):
                    a = np.array([cuts[0][i], cuts[1][j], cuts[2][k]])
                    b = np.array([cuts[0][i + 1], cuts[1][j + 1], cuts[2][k + 1]])
                    sides = set()
                    if i > 0: sides.add(1)
                    if i < len(cuts[0]) - 2: sides.add(0)
                    if j > 0: sides.add(3)
                    if j < len(cuts[1]) - 2: sides.add(2)
                    if k > 0: sides.add(5)
                    if k < len(cuts[2]) - 2: sides.add(4)
                    poly = Poly.box(key, a, b, tile, sides)
                    c = (a + b) / 2
                    inside = np.where(((los <= c + 1e-7) & (c <= his + 1e-7)).all(1))[0]
                    if len(inside):
                        owned[ids[inside[0]]].append(poly)
                        continue
                    gap = np.maximum(0, np.maximum(los - b, a - his))
                    dist = np.linalg.norm(gap, axis=1) + np.where(los[:, 1] > c[1], 0.05, 0.0)
                    riders[ids[int(np.argmin(dist))]].append(poly)
    return owned, riders


def read_glb(path):
    data = path.read_bytes()
    assert data[:4] == b"glTF"
    off, js, bin_ = 12, None, b""
    while off < len(data):
        ln, typ = struct.unpack_from("<I4s", data, off)
        chunk = data[off + 8: off + 8 + ln]
        if typ == b"JSON":
            js = json.loads(chunk)
        elif typ == b"BIN\0":
            bin_ = chunk
        off += 8 + ln
    return js, bin_


def accessor(js, bin_, i):
    a = js["accessors"][i]
    bv = js["bufferViews"][a["bufferView"]]
    comp = {5126: np.float32, 5125: np.uint32, 5123: np.uint16, 5121: np.uint8, 5122: np.int16, 5120: np.int8}[a["componentType"]]
    n = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4}[a["type"]]
    item = np.dtype(comp).itemsize * n
    stride = bv.get("byteStride", item)
    start = bv.get("byteOffset", 0) + a.get("byteOffset", 0)
    raw = np.frombuffer(bin_, np.uint8, count=stride * (a["count"] - 1) + item, offset=start)
    rows = np.lib.stride_tricks.as_strided(raw, (a["count"], item), (stride, 1))
    out = np.frombuffer(rows.copy().tobytes(), comp).reshape(a["count"], n).astype(np.float64)
    if a.get("normalized"):
        out /= float(np.iinfo(comp).max)
    return out


def node_matrix(n):
    if "matrix" in n:
        return np.array(n["matrix"], float).reshape(4, 4).T
    t = np.array(n.get("translation", [0, 0, 0]), float)
    x, y, z, w = n.get("rotation", [0, 0, 0, 1])
    s = np.array(n.get("scale", [1, 1, 1]), float)
    r = np.array([[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
                  [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
                  [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]])
    m = np.eye(4)
    m[:3, :3] = r * s
    m[:3, 3] = t
    return m


def car_triangles(layout):
    """World-space triangles of the car instance: per material index, (P [n,3,3], N [n,3,3], UV [n,3,2])."""
    js, bin_ = read_glb(DIR / layout["carModel"]["path"])
    yaw = math.radians(layout["carModel"]["yawDegrees"])
    inst = np.eye(4)
    inst[:3, :3] = [[math.cos(yaw), 0, math.sin(yaw)], [0, 1, 0], [-math.sin(yaw), 0, math.cos(yaw)]]
    inst[:3, 3] = layout["carModel"]["translation"]
    out = {}
    scene = js["scenes"][js.get("scene", 0)]

    def walk(ni, parent):
        n = js["nodes"][ni]
        m = parent @ node_matrix(n)
        if "mesh" in n:
            for prim in js["meshes"][n["mesh"]]["primitives"]:
                if prim.get("mode", 4) != 4:
                    continue
                at = prim["attributes"]
                p = accessor(js, bin_, at["POSITION"])
                nr = accessor(js, bin_, at["NORMAL"]) if "NORMAL" in at else np.zeros_like(p)
                uv = accessor(js, bin_, at["TEXCOORD_0"]) if "TEXCOORD_0" in at else np.zeros((len(p), 2))
                idx = accessor(js, bin_, prim["indices"]).astype(np.int64).reshape(-1) if "indices" in prim else np.arange(len(p))
                pw = p @ m[:3, :3].T + m[:3, 3]
                nm = np.linalg.inv(m[:3, :3]).T
                nw = nr @ nm.T
                nw /= np.maximum(np.linalg.norm(nw, axis=1, keepdims=True), 1e-9)
                if np.linalg.det(m[:3, :3]) < 0:
                    idx = idx.reshape(-1, 3)[:, [0, 2, 1]].reshape(-1)
                tri = idx.reshape(-1, 3)
                e = out.setdefault(prim.get("material", -1), [[], [], []])
                e[0].append(pw[tri]); e[1].append(nw[tri]); e[2].append(uv[tri])
        for c in n.get("children", []):
            walk(c, m)
    for r in scene["nodes"]:
        walk(r, inst)
    return {k: tuple(np.concatenate(v[i]) for i in range(3)) for k, v in out.items()}, js, bin_


def clip_tris(P, N, UV, planes):
    """Clip triangle soup to the convex region n.p <= d (polygons fanned back to triangles)."""
    polys = [(P[i], N[i], UV[i]) for i in range(len(P))]
    for n, d in planes:
        n = np.asarray(n)
        nxt = []
        for p, nn, uv in polys:
            s = p @ n - d
            if (s <= EPS).all():
                nxt.append((p, nn, uv)); continue
            if (s > -EPS).all():
                continue
            rp, rn, ru = [], [], []
            m = len(p)
            for i in range(m):
                j = (i + 1) % m
                if s[i] <= EPS:
                    rp.append(p[i]); rn.append(nn[i]); ru.append(uv[i])
                if (s[i] < -EPS and s[j] > EPS) or (s[i] > EPS and s[j] < -EPS):
                    t = s[i] / (s[i] - s[j])
                    rp.append(p[i] + (p[j] - p[i]) * t); rn.append(nn[i] + (nn[j] - nn[i]) * t); ru.append(uv[i] + (uv[j] - uv[i]) * t)
            if len(rp) >= 3:
                nxt.append((np.array(rp), np.array(rn), np.array(ru)))
        polys = nxt
    tp, tn, tu = [], [], []
    for p, nn, uv in polys:
        for k in range(1, len(p) - 1):
            tp.append(p[[0, k, k + 1]]); tn.append(nn[[0, k, k + 1]]); tu.append(uv[[0, k, k + 1]])
    if not tp:
        return None
    return np.array(tp), np.array(tn), np.array(tu)

# ----------------------------------------------------------------------------------- pieces


def box_planes(lo, hi):
    return [((1, 0, 0), hi[0]), ((-1, 0, 0), -lo[0]), ((0, 1, 0), hi[1]), ((0, -1, 0), -lo[1]), ((0, 0, 1), hi[2]), ((0, 0, -1), -lo[2])]


def cell_centre(planes, lo, hi):
    """A point inside the cell: the region box centre pulled inside by projection onto violated planes."""
    c = (np.array(lo) + np.array(hi)) / 2
    for _ in range(50):
        moved = False
        for n, d in planes:
            n = np.asarray(n); s = c @ n - d
            if s > -1e-4:
                c = c - n * (s + 1e-3); moved = True
        if not moved:
            break
    return c


def signed_distance(planes, p):
    return max(float(np.dot(n, p) - d) for n, d in planes)


def build_pieces(ex, owned, riders, car):
    regions, pieces = ex["regions"], ex["pieces"]
    children = {}
    for pid, pc in pieces.items():
        if pc["parent"]:
            children.setdefault(pc["parent"], []).append(pid)
    # Riders follow the hierarchy: at each split a rider goes to the child whose cell is nearest to its centre.
    rider_of = {}

    def give(pid, items):
        rider_of[pid] = items
        kids = children.get(pid, [])
        if not kids:
            return
        split = {k: [] for k in kids}
        for it in items:
            c = it[1]
            best = min(kids, key=lambda k: signed_distance(planes_of(k), c))
            split[best].append(it)
        for k in kids:
            give(k, split[k])

    def planes_of(pid):
        return [(np.array(p[:3]), p[3]) for p in pieces[pid]["planes"]]
    building, cars = {}, {}
    for pid, pc in pieces.items():
        if pc["root"]:
            r = regions[pc["region"]]
            if r["car"]:
                items = []
            else:
                items = []
                for poly in riders.get(pc["region"], []):
                    c = np.mean([f[0].mean(0) for f in poly.faces], 0)
                    items.append((poly, c))
            give(pid, items)
    car_by_region = {}
    for i, r in enumerate(regions):
        if r["car"]:
            car_by_region[i] = {}
            for mat, (P, N, UV) in car.items():
                got = clip_tris(P, N, UV, box_planes(r["lo"], r["hi"]))
                if got is not None:
                    car_by_region[i][mat] = got
    for pid, pc in pieces.items():
        r = regions[pc["region"]]
        planes = planes_of(pid)
        if r["car"]:
            out = {}
            for mat, (P, N, UV) in car_by_region[pc["region"]].items():
                got = P, N, UV
                if not pc["root"]:
                    got = clip_tris(P, N, UV, planes)
                if got is not None:
                    out[mat] = got
            cars[pid] = out
            continue
        sink = Sink()
        centre = cell_centre(planes, r["lo"], r["hi"])
        cell_lo = np.array(r["lo"]); cell_hi = np.array(r["hi"])
        for poly in owned[pc["region"]]:
            if pc["root"]:
                emit_poly(sink, poly)
                continue
            q = poly.copy()
            ok = True
            for n, d in planes:
                if not q.clip(n, d):
                    ok = False; break
            if ok:
                emit_poly(sink, q, shrink_to=centre, rebar=True)
        for poly, _ in rider_of.get(pid, []):
            emit_poly(sink, poly)
        building[pid] = sink
    return building, cars

# ----------------------------------------------------------------------------------- glTF


class Gltf:
    def __init__(self):
        self.blob = bytearray()
        self.views, self.accessors, self.meshes, self.nodes = [], [], [], []

    def push(self, arr, typ, ctype, target=None, minmax=False):
        data = arr.tobytes()
        while len(self.blob) % 4:
            self.blob.append(0)
        off = len(self.blob); self.blob.extend(data)
        v = {"buffer": 0, "byteOffset": off, "byteLength": len(data)}
        if target:
            v["target"] = target
        self.views.append(v)
        a = {"bufferView": len(self.views) - 1, "componentType": ctype, "count": len(arr), "type": typ}
        if minmax:
            a["min"] = arr.min(0).tolist() if arr.ndim > 1 else [float(arr.min())]
            a["max"] = arr.max(0).tolist() if arr.ndim > 1 else [float(arr.max())]
        self.accessors.append(a)
        return len(self.accessors) - 1

    def mesh(self, name, prims):
        """prims: list of (material index, P [n,3], N [n,3], UV [n,2]) unindexed triangles."""
        out = []
        for mat, p, n, uv in prims:
            if len(p) < 3:
                continue
            p = p.astype(np.float32); n = n.astype(np.float32); uv = uv.astype(np.float32)
            n /= np.maximum(np.linalg.norm(n, axis=1, keepdims=True), 1e-9)
            tri = p.reshape(-1, 3, 3)
            face = np.cross(tri[:, 1] - tri[:, 0], tri[:, 2] - tri[:, 0])
            flip = (face * n.reshape(-1, 3, 3).sum(1)).sum(1) < 0
            idx = np.arange(len(p), dtype=np.uint32).reshape(-1, 3)
            idx[flip] = idx[flip][:, [0, 2, 1]]
            prim = {"attributes": {"POSITION": self.push(p, "VEC3", 5126, 34962, True),
                                   "NORMAL": self.push(n, "VEC3", 5126, 34962),
                                   "TEXCOORD_0": self.push(uv, "VEC2", 5126, 34962)},
                    "indices": self.push(idx.reshape(-1), "SCALAR", 5125, 34963)}
            if mat is not None and mat >= 0:
                prim["material"] = mat
            out.append(prim)
        if not out:
            return None
        self.meshes.append({"name": name, "primitives": out})
        return len(self.meshes) - 1


def quat(m):
    u, _, vt = np.linalg.svd(np.array(m, float).reshape(3, 3))
    r = u @ vt
    if np.linalg.det(r) < 0:
        u[:, -1] *= -1; r = u @ vt
    t = np.trace(r)
    if t > 0:
        s = math.sqrt(t + 1) * 2
        q = [(r[2, 1] - r[1, 2]) / s, (r[0, 2] - r[2, 0]) / s, (r[1, 0] - r[0, 1]) / s, s / 4]
    else:
        i = int(np.argmax(np.diag(r)))
        j, k = (i + 1) % 3, (i + 2) % 3
        s = math.sqrt(1 + r[i, i] - r[j, j] - r[k, k]) * 2
        q = [0, 0, 0, 0]
        q[i] = s / 4
        q[j] = (r[j, i] + r[i, j]) / s
        q[k] = (r[k, i] + r[i, k]) / s
        q[3] = (r[k, j] - r[j, k]) / s
    return np.array(q)


def tracks(ex):
    """Per piece: visibility per frame and pose per frame (None = identity)."""
    frames = ex["frames"]
    vis = {pid: np.zeros(len(frames), bool) for pid in ex["pieces"]}
    pose = {}
    for f, fr in enumerate(frames):
        for pid in fr["still"]:
            vis[str(pid)][f] = True
        for row in fr["moving"]:
            pid = str(row[0])
            vis[pid][f] = True
            pose.setdefault(pid, {})[f] = (quat(row[1:10]), np.array(row[10:13]))
    return vis, pose


def animate(g, node_of, vis, pose, fps):
    times_all = np.arange(len(next(iter(vis.values())))) / fps
    samplers, channels = [], []

    def channel(node, path, t, values, interp):
        ti = g.push(np.asarray(t, np.float32), "SCALAR", 5126, minmax=True)
        vi = g.push(np.asarray(values, np.float32), "VEC4" if path == "rotation" else "VEC3", 5126)
        samplers.append({"input": ti, "output": vi, "interpolation": interp})
        channels.append({"sampler": len(samplers) - 1, "target": {"node": node, "path": path}})
    # renderbench refuses an animation whose pose does not change in its first half second (nothing moves before the
    # first shot): an empty marker node moves then.
    g.nodes.append({"name": "collapse_clock"})
    # renderbench loops clips: the clock runs a minute past the last tick so the rubble holds instead of the intact
    # building coming back at the end of the video.
    channel(len(g.nodes) - 1, "translation", [0.0, 0.5, times_all[-1] + 60.0], [[0, 0, 0], [0, 0.01, 0], [0, 0.01, 0]], "LINEAR")
    for pid, node in node_of.items():
        v = vis[pid]
        g.nodes[node]["scale"] = [1, 1, 1] if v[0] else [0, 0, 0]
        if not v.all():
            change = [0] + [f for f in range(1, len(v)) if v[f] != v[f - 1]]
            if len(change) > 1:
                channel(node, "scale", times_all[change], [[1, 1, 1] if v[f] else [0, 0, 0] for f in change], "STEP")
        ps = pose.get(pid)
        if not ps:
            continue
        frames = sorted(ps)
        first = frames[0]
        keys_t, keys_q, keys_p = [], [], []
        if first > 0:
            keys_t.append(times_all[first - 1]); keys_q.append([0, 0, 0, 1]); keys_p.append([0, 0, 0])
        prev = None
        for f in frames:
            q, t = ps[f]
            if prev is not None and np.dot(q, prev[0]) < 0:
                q = -q
            keys_t.append(times_all[f]); keys_q.append(q); keys_p.append(t)
            prev = (q, t)
        # drop keys inside runs of identical poses
        keep = [0]
        for i in range(1, len(keys_t) - 1):
            same = np.allclose(keys_q[i], keys_q[i - 1], atol=1e-5) and np.allclose(keys_q[i], keys_q[i + 1], atol=1e-5) and \
                np.allclose(keys_p[i], keys_p[i - 1], atol=1e-5) and np.allclose(keys_p[i], keys_p[i + 1], atol=1e-5)
            if not same:
                keep.append(i)
        if len(keys_t) > 1:
            keep.append(len(keys_t) - 1)
        kt = [keys_t[i] for i in keep]
        channel(node, "rotation", kt, [keys_q[i] for i in keep], "LINEAR")
        channel(node, "translation", kt, [keys_p[i] for i in keep], "LINEAR")
    return {"name": "collapse", "samplers": samplers, "channels": channels}


# renderbench builds one GI chunk per model and refuses a chunk over 1M triangles
# (engine/render/GiChunkedGeometry.h): the building is written as several models below that.
GI_CHUNK_TRIANGLES = 900_000


def write_building(ex, building, vis, pose, mats):
    """Writes collapse_building.gltf (+ collapse_building_2.gltf, ... when over GI_CHUNK_TRIANGLES); returns
    (pieces, triangles, model file names)."""
    index = mats["index"]
    parts, current, count = [], [], 0
    for pid, sink in building.items():
        prims = [(index[key], np.concatenate(p), np.concatenate(n), np.concatenate(uv)) for key, (p, n, uv) in sink.parts.items()]
        tris = sum(len(pr[1]) // 3 for pr in prims)
        if current and count + tris > GI_CHUNK_TRIANGLES:
            parts.append(current)
            current, count = [], 0
        current.append((pid, prims))
        count += tris
    if current:
        parts.append(current)
    names, pieces, total = [], 0, 0
    for k, part in enumerate(parts):
        stem = "collapse_building" if k == 0 else f"collapse_building_{k + 1}"
        g = Gltf()
        node_of = {}
        for pid, prims in part:
            m = g.mesh(pid, prims)
            if m is None:
                continue
            g.nodes.append({"name": "piece_" + pid, "mesh": m})
            node_of[pid] = len(g.nodes) - 1
            total += sum(len(pr[1]) // 3 for pr in prims)
        anim = animate(g, node_of, vis, pose, ex["tickRate"])
        (DIR / f"{stem}.bin").write_bytes(bytes(g.blob))
        gltf = {"asset": {"version": "2.0", "generator": "AIVERSE tools/renderbench/shatter_collapse.py"},
                "extensionsUsed": ["KHR_materials_emissive_strength"],
                "scene": 0, "scenes": [{"nodes": list(range(len(g.nodes)))}], "nodes": g.nodes, "meshes": g.meshes,
                "materials": mats["materials"], "images": [{"uri": u} for u in mats["images"]], "textures": mats["textures"],
                "samplers": [{"magFilter": 9729, "minFilter": 9987, "wrapS": 10497, "wrapT": 10497}],
                "animations": [anim],
                "buffers": [{"uri": f"{stem}.bin", "byteLength": len(g.blob)}], "bufferViews": g.views, "accessors": g.accessors}
        (DIR / f"{stem}.gltf").write_text(json.dumps(gltf))
        names.append(f"{stem}.gltf")
        pieces += len(node_of)
    for stale in DIR.glob("collapse_building_*.gltf"):
        if stale.name not in names:
            stale.unlink()
            stale.with_suffix(".bin").unlink(missing_ok=True)
    return pieces, total, names


def write_car(ex, cars, vis, pose, src_js, src_bin):
    g = Gltf()
    # Keep the source images (their buffer views) first, then add the pieces.
    g.blob.extend(src_bin)
    image_views = {}
    for img in src_js.get("images", []):
        if "bufferView" in img:
            bv = dict(src_js["bufferViews"][img["bufferView"]])
            bv.pop("target", None); bv.pop("byteStride", None)
            g.views.append(bv)
            image_views[id(img)] = len(g.views) - 1
    images = []
    for img in src_js.get("images", []):
        e = {k: v for k, v in img.items() if k != "bufferView"}
        if id(img) in image_views:
            e["bufferView"] = image_views[id(img)]
        images.append(e)
    node_of = {}
    for pid, parts in cars.items():
        prims = [(mat, P.reshape(-1, 3), N.reshape(-1, 3), UV.reshape(-1, 2)) for mat, (P, N, UV) in parts.items()]
        m = g.mesh(pid, prims)
        if m is None:
            continue
        g.nodes.append({"name": "car_" + pid, "mesh": m})
        node_of[pid] = len(g.nodes) - 1
    anim = animate(g, node_of, vis, pose, ex["tickRate"])
    while len(g.blob) % 4:
        g.blob.append(0)
    gltf = {"asset": {"version": "2.0", "generator": "AIVERSE tools/renderbench/shatter_collapse.py (CarConcept, CC-BY 4.0)"},
            "scene": 0, "scenes": [{"nodes": list(range(len(g.nodes)))}], "nodes": g.nodes, "meshes": g.meshes,
            "materials": src_js.get("materials", []), "textures": src_js.get("textures", []), "images": images,
            "samplers": src_js.get("samplers", []), "animations": [anim],
            "buffers": [{"byteLength": len(g.blob)}], "bufferViews": g.views, "accessors": g.accessors}
    for k in ("extensionsUsed", "extensionsRequired"):
        if k in src_js:
            gltf[k] = src_js[k]
    js = json.dumps(gltf).encode()
    js += b" " * ((4 - len(js) % 4) % 4)
    out = struct.pack("<4sII", b"glTF", 2, 12 + 8 + len(js) + 8 + len(g.blob))
    out += struct.pack("<I4s", len(js), b"JSON") + js + struct.pack("<I4s", len(g.blob), b"BIN\0") + bytes(g.blob)
    (DIR / "collapse_car.glb").write_bytes(out)
    return len(node_of)


def write_tour(ex):
    """First-person camera from the simulation (renderbench tour: 0.1 s shots joined into continuous motion)."""
    poses = []
    for fr in ex["frames"]:
        e = np.array(fr["eye"], float)
        yaw, pitch = fr["yaw"], fr["pitch"]
        fwd = np.array([-math.sin(yaw) * math.cos(pitch), math.sin(pitch), -math.cos(yaw) * math.cos(pitch)])
        poses.append({"eye": [round(v, 5) for v in e.tolist()], "target": [round(v, 5) for v in (e + fwd * 10).tolist()],
                      "fovYDegrees": 60})
    step = max(1, round(0.1 * ex["tickRate"]))
    shots = [{"from": poses[i], "to": poses[min(i + step, len(poses) - 1)], "duration": step / ex["tickRate"]}
             for i in range(0, len(poses) - 1, step)]
    (DIR / "tour.json").write_text(json.dumps({"continuousMotion": True, "shots": shots}))


def main():
    ex = load_export()
    layout = json.loads((DIR / "layout.json").read_text())
    solids = json.loads((DIR / "hero_solids.json").read_text())
    mats = json.loads((DIR / "materials.json").read_text())
    owned, riders = split_solids(solids, ex["regions"])
    car, src_js, src_bin = car_triangles(layout)
    building, cars = build_pieces(ex, owned, riders, car)
    vis, pose = tracks(ex)
    nb, tris, building_models = write_building(ex, building, vis, pose, mats)
    nc = write_car(ex, cars, vis, pose, src_js, src_bin)
    write_tour(ex)
    scene = json.loads((DIR / "scene.json").read_text())
    scene["models"] = list(scene.get("models", [])) + [{"path": m, "animation": m} for m in building_models] + [
        {"path": "collapse_car.glb", "animation": "collapse_car.glb"}]
    (DIR / "scene_collapse.json").write_text(json.dumps(scene, indent=2))
    print(f"shatter collapse: {nb} building pieces ({tris} triangles in {len(building_models)} models), {nc} car pieces, {len(ex['frames'])} ticks -> {DIR}")


if __name__ == "__main__":
    main()
