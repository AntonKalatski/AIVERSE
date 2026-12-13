#!/usr/bin/env python3
"""Generate the AIVERSE museum: a walkable renderbench scene.

A round atrium (radius 11 m) open to the sky through an oculus, with a spiral ramp climbing
2.5 turns along the wall. Five themed halls branch off the ramp, one per half turn, and a
terrace closes the ramp at the top. A sign at every entrance says what the hall shows.

  hall 1  (0.00 m)  PBR materials           hall 4  (6.75 m)  glass and reflections
  hall 2  (2.25 m)  Luma direct light       hall 5  (9.00 m)  STRATA virtual geometry
  hall 3  (4.50 m)  dynamic GI (Cornell)    terrace (11.25 m) atrium: volumetric light, TerraWeave

The TerraWeave tree and grass in the atrium are exported by the engine's own
aiverse_terraweave_vegetation tool (see demos/museum/run.command); this script writes the
ground snapshot for it and leaves a placeholder entry in scene.json that run.command fills.

Usage: python3 museum_showcase.py <output-folder> [--no-strata]
Writes museum.gltf (architecture: collision + Luma casters), detail.gltf (high-poly props),
strata/*.gltf + strata.json (GeometryScene with STRATA on), textures/, scene.json, tour.json,
terra-ground.json. Needs numpy and Pillow; fonts come from third_party/fonts/inter.
"""
import json
import math
import os
import sys
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFont

OUT = Path(sys.argv[1] if len(sys.argv) > 1 else "museum")
WITH_STRATA = "--no-strata" not in sys.argv[2:]
# Optional hardware ray-traced reflections (PRISMA rayTracedReflections, hybrid: SSR first, rays where SSR
# misses, then box probes / environment). Off by default; on with --rt or AIVERSE_MUSEUM_RT=1. Devices
# without ray tracing report the effect inactive and render exactly the scene without it.
# shadowRays: the sun at reflection hits is occluded by a TLAS ray; without it every indoor hit is sunlit
# (hall 4 floor: reflected walls ~9x the raster walls; with it 1.06x, lavapipe).
# glass: the glass cases / panes appear in the floor reflections (rt/shading-complete); hitAo: reflected walls are
# darkened at contacts like the SSAO-darkened raster walls (hall 4 with SSAO: 1.14 -> 1.05, lavapipe).
WITH_RT = "--rt" in sys.argv[2:] or os.environ.get("AIVERSE_MUSEUM_RT", "") == "1"
sys.argv = [sys.argv[0], str(OUT)]          # material_showcase reads its output folder from argv
sys.path.insert(0, str(Path(__file__).resolve().parent))
import material_showcase as ms               # noqa: E402  (shared textures and primitives)

REPO = Path(__file__).resolve().parents[2]
_FONTS = next((d for d in (REPO / "third_party/fonts/inter", Path(__file__).resolve().parent / "fonts") if (d / "Inter-SemiBold.ttf").exists()),
              REPO / "third_party/fonts/inter")
FONT_BOLD = _FONTS / "Inter-SemiBold.ttf"
FONT_REG = _FONTS / "Inter-Regular.ttf"
TAU = 2 * math.pi

import museum_arch as A                      # noqa: E402  (architecture: drum, ramp, roof, rooms, landscape)
import museum_textures as mt                 # noqa: E402  (wall panels, floor, wear decals, ground)

R_IN, R_OUT, R_W = A.R_IN, A.R_OUT, A.R_W   # ramp band; drum inner / outer face
RISE, TURNS, TOP = A.RISE, A.TURNS, A.TOP   # 4.5 m per turn, terrace at 11.25 m
WALL_TOP, ROOF_TOP = A.WALL_TOP, A.ROOF_TOP # roof underside 15.0, walkable roof deck 15.4
OCULUS = A.OCULUS
LIGHT_SCALE = 0.35               # recipe intensities were tuned for Luma; the light grid is brighter
DOOR_W, DOOR_H = A.DOOR_W, A.DOOR_H
ROOM_U0, ROOM_U1, ROOM_V, ROOM_H = R_W, A.HALL_U1, A.HALL_V, A.HALL_H
BLOCK_U, BLOCK_V = A.BLOCK_U, A.BLOCK_V
Tris, box, to_world = A.Tris, A.box, A.to_world


def yaw_quat(deg):
    a = math.radians(deg) / 2
    return [0, math.sin(a), 0, math.cos(a)]


def height_at(phi):
    """Walkable ramp height (flat landings in front of every hall)."""
    return A.deck_height(phi)


# ----------------------------------------------------------------------------------- wear

def scratch_mask(w, h, seed, count, length=(0.02, 0.18), width=(1, 2), arcs=True, dents=0, ss=3):
    """Scratches (and optional dents/chips) as a float mask 0..1, tiling-safe and anti-aliased:
    strokes are drawn supersampled (ss x), tapered at both ends, grouped in a few clusters that
    share a direction (wear happens in places), then filtered down to the map size."""
    from PIL import ImageFilter
    rng = np.random.default_rng(seed)
    W, H = w * ss, h * ss
    img = Image.new("L", (W, H), 0)
    d = ImageDraw.Draw(img)
    clusters = [(rng.random(), rng.random(), rng.random() * math.pi, rng.uniform(0.08, 0.2)) for _ in range(max(1, count // 30))]
    def wrapped(fn, x, y):
        for ox in (-W, 0, W):
            for oy in (-H, 0, H):
                fn(x + ox, y + oy)
    for _ in range(count):
        cx, cy, cang, spread = clusters[rng.integers(len(clusters))]
        x, y = ((cx + rng.normal(0, spread)) % 1) * W, ((cy + rng.normal(0, spread)) % 1) * H
        ang = cang + rng.normal(0, 0.3)
        L = rng.uniform(*length) * W
        bend = rng.normal(0, 0.2) if arcs else 0
        peak = rng.uniform(0.35, 1.0)
        wid = max(1, int(round(rng.uniform(width[0], width[1]) * ss * 0.7)))
        pts = [(math.cos(ang + bend * (k / 10 - .5)) * L * (k / 10 - .5), math.sin(ang + bend * (k / 10 - .5)) * L * (k / 10 - .5)) for k in range(11)]
        def stroke(px, py):
            for k in range(10):
                val = int(255 * peak * math.sin(math.pi * (k + 0.5) / 10) ** 0.7)
                d.line([(px + pts[k][0], py + pts[k][1]), (px + pts[k + 1][0], py + pts[k + 1][1])], fill=val, width=wid)
        wrapped(stroke, x, y)
    for _ in range(dents):
        cx, cy, _, spread = clusters[rng.integers(len(clusters))]
        x, y = ((cx + rng.normal(0, spread)) % 1) * W, ((cy + rng.normal(0, spread)) % 1) * H
        r = rng.uniform(1.5, 4) * W / 1024
        e = rng.uniform(.5, 1)
        val = int(rng.uniform(120, 230))
        wrapped(lambda px, py: d.ellipse([px - r, py - r * e, px + r, py + r * e], fill=val), x, y)
    img = img.filter(ImageFilter.GaussianBlur(ss * 0.4)).resize((w, h), Image.LANCZOS)
    return np.asarray(img, np.float32) / 255


def apply_wear(albedo=None, orm=None, normal=None, seed=1, count=300, rough_add=0.3, light=0.0, dark=0.0,
               depth=0.0, dents=0, length=(0.02, 0.18), width=(1, 2), rough_base=None):
    """Burn scratches into existing PNG maps (albedo lighten/darken, ORM roughness, normal grooves)."""
    def load(uri):
        return np.asarray(Image.open(OUT / uri).convert("RGB"), np.float32) / 255
    def store(uri, arr):
        Image.fromarray(np.clip(arr * 255 + 0.5, 0, 255).astype(np.uint8)).save(OUT / uri, optimize=True)
    ref = load(orm or albedo)
    h, w = ref.shape[:2]
    m = scratch_mask(w, h, seed, count, length, width, dents=dents)
    if albedo and (light or dark):
        a = load(albedo); a = a * (1 - dark * m[..., None]) + light * m[..., None] * (1 - a); store(albedo, a)
    if orm:
        o = load(orm)
        if rough_base is not None: o[..., 1] = rough_base
        o[..., 1] = np.clip(o[..., 1] + rough_add * m, 0, 1); store(orm, o)
    if normal and depth:
        n = load(normal) * 2 - 1
        gy, gx = np.gradient(m)
        n[..., 0] += gx * depth; n[..., 1] -= gy * depth
        n /= np.linalg.norm(n, axis=-1, keepdims=True); store(normal, n * 0.5 + 0.5)


def wear_orm(name, rough, metal, seed, count):
    """Shared ORM for untextured polished metals: base roughness plus fine scuffs."""
    ms.TEX.mkdir(parents=True, exist_ok=True)
    n = 1024
    arr = np.stack([np.ones((n, n)), np.full((n, n), rough), np.full((n, n), metal)], -1)
    Image.fromarray((arr * 255 + .5).astype(np.uint8)).save(ms.TEX / f"{name}.png")
    # Fewer, finer scuffs than before (count / 4), in clusters rather than everywhere.
    apply_wear(orm=f"textures/{name}.png", seed=seed, count=max(20, count // 4), rough_add=0.22, length=(0.01, 0.08), width=(0.6, 1.0))
    return f"textures/{name}.png"


def sign_texture(name, title, lines, accent):
    W, H = 1600, 900
    img = Image.new("RGB", (W, H), (14, 15, 18))
    d = ImageDraw.Draw(img)
    d.rectangle([0, 0, 22, H], fill=accent)
    big = ImageFont.truetype(str(FONT_BOLD), 92)
    small = ImageFont.truetype(str(FONT_REG), 50)
    d.text((80, 70), title, font=big, fill=(245, 244, 240))
    y = 230
    for line in lines:
        d.text((80, y), line, font=small, fill=(200, 204, 210)); y += 76
    d.text((80, H - 90), "AIVERSE · native renderbench", font=ImageFont.truetype(str(FONT_REG), 34), fill=(120, 126, 134))
    ms.TEX.mkdir(parents=True, exist_ok=True)
    img.save(ms.TEX / f"sign_{name}.png", optimize=True)
    return f"textures/sign_{name}.png"


# ----------------------------------------------------------------------------------- STRATA sculptures

def icosphere(level):
    t = (1 + 5 ** 0.5) / 2
    v = np.array([[-1, t, 0], [1, t, 0], [-1, -t, 0], [1, -t, 0], [0, -1, t], [0, 1, t], [0, -1, -t], [0, 1, -t],
                  [t, 0, -1], [t, 0, 1], [-t, 0, -1], [-t, 0, 1]], float)
    f = np.array([[0, 11, 5], [0, 5, 1], [0, 1, 7], [0, 7, 10], [0, 10, 11], [1, 5, 9], [5, 11, 4], [11, 10, 2],
                  [10, 7, 6], [7, 1, 8], [3, 9, 4], [3, 4, 2], [3, 2, 6], [3, 6, 8], [3, 8, 9], [4, 9, 5],
                  [2, 4, 11], [6, 2, 10], [8, 6, 7], [9, 8, 1]])
    v /= np.linalg.norm(v, axis=1, keepdims=True)
    for _ in range(level):
        e = np.sort(np.concatenate([f[:, [0, 1]], f[:, [1, 2]], f[:, [2, 0]]]), 1)
        uniq, inv = np.unique(e, axis=0, return_inverse=True)
        mid = v[uniq[:, 0]] + v[uniq[:, 1]]
        mid /= np.linalg.norm(mid, axis=1, keepdims=True)
        base = len(v)
        v = np.vstack([v, mid])
        n = len(f)
        a, b, c = inv[:n] + base, inv[n:2 * n] + base, inv[2 * n:] + base
        f = np.vstack([np.stack([f[:, 0], a, c], 1), np.stack([f[:, 1], b, a], 1),
                       np.stack([f[:, 2], c, b], 1), np.stack([a, b, c], 1)])
    return v, f


def smooth_normals(v, f):
    n = np.zeros_like(v)
    fn = np.cross(v[f[:, 1]] - v[f[:, 0]], v[f[:, 2]] - v[f[:, 0]])
    for k in range(3):
        np.add.at(n, f[:, k], fn)
    return n / np.maximum(np.linalg.norm(n, axis=1, keepdims=True), 1e-12)


def noise3(p, freq, seed):
    """Cheap smooth 3D value noise from summed random plane waves (vectorised)."""
    rng = np.random.default_rng(seed)
    out = np.zeros(len(p))
    for k in range(24):
        d = rng.standard_normal(3); d /= np.linalg.norm(d)
        f = freq * (1 + 0.6 * k ** 0.5)
        out += np.sin(p @ d * f + rng.random() * TAU) / (1 + 0.35 * k)
    return out / 4.0


def sculpture_idol():
    v, f = icosphere(7)                                    # 0.33 M triangles
    d = noise3(v, 3.0, 1) * 0.12 + noise3(v, 11.0, 2) * 0.035 + np.abs(noise3(v, 34.0, 3)) * 0.012
    v = v * (1 + d)[:, None] * np.array([0.75, 1.15, 0.75])
    return v, f


def sculpture_knot(n_u=1400, n_v=180):
    u = np.linspace(0, TAU, n_u, endpoint=False)
    w = np.linspace(0, TAU, n_v, endpoint=False)
    p, q = 3, 4
    def curve(t):
        r = 2 + np.cos(q * t)
        return np.stack([r * np.cos(p * t), -np.sin(q * t), r * np.sin(p * t)], -1) * 0.32
    c = curve(u); dc = curve(u + 1e-3) - c
    tvec = dc / np.linalg.norm(dc, axis=1, keepdims=True)
    nvec = np.cross(tvec, [0, 1, 0]); nvec /= np.linalg.norm(nvec, axis=1, keepdims=True)
    bvec = np.cross(tvec, nvec)
    ripple = 0.13 + 0.025 * np.sin(u[:, None] * 60 + w[None, :] * 3) + 0.012 * np.sin(w[None, :] * 14 - u[:, None] * 9)
    pts = c[:, None, :] + ripple[..., None] * (np.cos(w)[None, :, None] * nvec[:, None, :] + np.sin(w)[None, :, None] * bvec[:, None, :])
    v = pts.reshape(-1, 3)
    i, j = np.meshgrid(np.arange(n_u), np.arange(n_v), indexing="ij")
    a = i * n_v + j; b = ((i + 1) % n_u) * n_v + j; cc = ((i + 1) % n_u) * n_v + (j + 1) % n_v; d = i * n_v + (j + 1) % n_v
    f = np.concatenate([np.stack([a, b, cc], -1).reshape(-1, 3), np.stack([a, cc, d], -1).reshape(-1, 3)])
    return v, f                                           # 0.50 M triangles


def sculpture_shell(n_u=1100, n_v=260):
    u = np.linspace(0, 6 * math.pi, n_u)
    w = np.linspace(0, TAU, n_v)
    U, Wv = np.meshgrid(u, w, indexing="ij")
    e = np.exp(0.11 * U)
    r = 0.06 * e * (1 + 0.04 * np.sin(Wv * 22))
    x = (0.05 * e + r * np.cos(Wv)) * np.cos(U)
    z = (0.05 * e + r * np.cos(Wv)) * np.sin(U)
    y = 0.09 * e + r * np.sin(Wv) - 0.15 * e
    v = np.stack([x, -y, z], -1).reshape(-1, 3)
    v = v / np.abs(v).max() * 0.95
    i, j = np.meshgrid(np.arange(n_u - 1), np.arange(n_v - 1), indexing="ij")
    a = i * n_v + j; b = (i + 1) * n_v + j; c = (i + 1) * n_v + j + 1; d = i * n_v + j + 1
    f = np.concatenate([np.stack([a, b, c], -1).reshape(-1, 3), np.stack([a, c, d], -1).reshape(-1, 3)])
    return v, f                                           # 0.57 M triangles


def write_dense_gltf(path, v, f, material):
    v = v.astype(np.float32)
    v[:, 1] -= v[:, 1].min()                             # stand on y = 0
    n = smooth_normals(v.astype(np.float64), f).astype(np.float32)
    idx = f.astype(np.uint32).reshape(-1)
    blob = v.tobytes() + n.tobytes() + idx.tobytes()
    lv, ln = len(v) * 12, len(n) * 12
    path.parent.mkdir(parents=True, exist_ok=True)
    path.with_suffix(".bin").write_bytes(blob)
    g = {"asset": {"version": "2.0", "generator": "AIVERSE museum_showcase.py"}, "scene": 0,
         "scenes": [{"nodes": [0]}], "nodes": [{"name": path.stem, "mesh": 0}],
         "meshes": [{"primitives": [{"attributes": {"POSITION": 0, "NORMAL": 1}, "indices": 2, "material": 0}]}],
         "materials": [material],
         "buffers": [{"uri": path.with_suffix(".bin").name, "byteLength": len(blob)}],
         "bufferViews": [{"buffer": 0, "byteOffset": 0, "byteLength": lv, "target": 34962},
                         {"buffer": 0, "byteOffset": lv, "byteLength": ln, "target": 34962},
                         {"buffer": 0, "byteOffset": lv + ln, "byteLength": len(idx) * 4, "target": 34963}],
         "accessors": [{"bufferView": 0, "componentType": 5126, "count": len(v), "type": "VEC3",
                        "min": v.min(0).tolist(), "max": v.max(0).tolist()},
                       {"bufferView": 1, "componentType": 5126, "count": len(n), "type": "VEC3"},
                       {"bufferView": 2, "componentType": 5125, "count": len(idx), "type": "SCALAR"}]}
    path.write_text(json.dumps(g))
    return len(f), float(v[:, 1].max())


# ----------------------------------------------------------------------------------- glTF writer

class Scene:
    def __init__(self):
        self.images, self.textures, self.materials, self.objects = [], [], [], []
        self.mat_index = {}

    def tex(self, uri):
        if uri not in self.images:
            self.images.append(uri); self.textures.append({"source": len(self.images) - 1, "sampler": 0})
        return {"index": self.images.index(uri)}

    def mat(self, name, color, metal, rough, alpha=1.0, albedo=None, ormt=None, normal=None, nscale=1.0,
            emissive=None, strength=None, blend=False, emissive_tex=None, occlusion=False):
        if name in self.mat_index:
            return self.mat_index[name]
        m = {"name": name, "pbrMetallicRoughness": {"baseColorFactor": list(color) + [alpha],
                                                     "metallicFactor": metal, "roughnessFactor": rough}}
        if albedo: m["pbrMetallicRoughness"]["baseColorTexture"] = self.tex(albedo)
        if ormt: m["pbrMetallicRoughness"]["metallicRoughnessTexture"] = self.tex(ormt)
        if normal: m["normalTexture"] = dict(self.tex(normal), scale=nscale)
        if occlusion and ormt: m["occlusionTexture"] = dict(self.tex(ormt), strength=1.0)   # ORM red = AO
        if emissive:
            m["emissiveFactor"] = emissive
            if emissive_tex: m["emissiveTexture"] = self.tex(emissive_tex)
            if strength: m["extensions"] = {"KHR_materials_emissive_strength": {"emissiveStrength": strength}}
        if blend: m["alphaMode"] = "BLEND"
        self.materials.append(m)
        self.mat_index[name] = len(self.materials) - 1
        return self.mat_index[name]

    def two_sided(self, mi):
        """Copy of material mi with glTF doubleSided. The renderer culls back faces in the sun shadow pass
        (closed meshes), so a one-sided shell - roof, ceilings, walls seen from outside - casts no sun
        shadow and lets the sun into the rooms; two-sided shells occlude it from both sides."""
        name = self.materials[mi]["name"] + "TwoSided"
        if name not in self.mat_index:
            self.materials.append(dict(self.materials[mi], name=name, doubleSided=True))
            self.mat_index[name] = len(self.materials) - 1
        return self.mat_index[name]

    def add(self, name, mesh, mi, t=(0, 0, 0), yaw=0.0):
        self.objects.append((name, mesh, mi, list(t), yaw))

    def write(self, path):
        blob = bytearray(); views, accessors, meshes, nodes = [], [], [], []
        def push(data, count, typ, ctype, target, minmax=None):
            while len(blob) % 4: blob.append(0)
            off = len(blob); blob.extend(data)
            views.append({"buffer": 0, "byteOffset": off, "byteLength": len(data), "target": target})
            acc = {"bufferView": len(views) - 1, "componentType": ctype, "count": count, "type": typ}
            if minmax: acc["min"], acc["max"] = minmax
            accessors.append(acc)
            return len(accessors) - 1
        total = 0
        for name, mesh, mi, t, yaw in self.objects:
            if not mesh.i:
                continue
            p = np.array(mesh.p, np.float32); n = np.array(mesh.n, np.float32); uv = np.array(mesh.uv, np.float32)
            n /= np.maximum(np.linalg.norm(n, axis=1, keepdims=True), 1e-9)
            idx = np.array(mesh.i, np.uint32).reshape(-1, 3)
            face = np.cross(p[idx[:, 1]] - p[idx[:, 0]], p[idx[:, 2]] - p[idx[:, 0]])
            flip = (face * (n[idx[:, 0]] + n[idx[:, 1]] + n[idx[:, 2]])).sum(1) < 0
            idx[flip] = idx[flip][:, [0, 2, 1]]
            idx = idx.reshape(-1)
            pa = push(p.tobytes(), len(p), "VEC3", 5126, 34962, (p.min(0).tolist(), p.max(0).tolist()))
            na = push(n.tobytes(), len(n), "VEC3", 5126, 34962)
            ua = push(uv.tobytes(), len(uv), "VEC2", 5126, 34962)
            ia = push(idx.tobytes(), len(idx), "SCALAR", 5125, 34963)
            attrs = {"POSITION": pa, "NORMAL": na, "TEXCOORD_0": ua}
            if getattr(mesh, "c", None) and len(mesh.c) == len(mesh.p):           # optional vertex colour
                attrs["COLOR_0"] = push(np.array(mesh.c, np.float32).tobytes(), len(mesh.c), "VEC4", 5126, 34962)
            meshes.append({"name": name, "primitives": [{"attributes": attrs, "indices": ia, "material": mi}]})
            node = {"name": name, "mesh": len(meshes) - 1, "translation": t}
            if yaw: node["rotation"] = yaw_quat(yaw)
            nodes.append(node)
            total += len(idx) // 3
        bin_name = path.with_suffix(".bin").name
        path.with_suffix(".bin").write_bytes(bytes(blob))
        g = {"asset": {"version": "2.0", "generator": "AIVERSE tools/renderbench/museum_showcase.py"},
             "extensionsUsed": ["KHR_materials_emissive_strength"],
             "scene": 0, "scenes": [{"nodes": list(range(len(nodes)))}], "nodes": nodes, "meshes": meshes,
             "materials": self.materials, "images": [{"uri": u} for u in self.images], "textures": self.textures,
             "samplers": [{"magFilter": 9729, "minFilter": 9987, "wrapS": 10497, "wrapT": 10497}],
             "buffers": [{"uri": bin_name, "byteLength": len(blob)}], "bufferViews": views, "accessors": accessors}
        if not self.images:
            for k in ("images", "textures", "samplers"):
                g.pop(k)
        path.write_text(json.dumps(g))
        return total


# ----------------------------------------------------------------------------------- room hooks

def hall_frame(hall_id, title, theta, floor_y, depth, half_width, height, door_w=DOOR_W, door_h=DOOR_H):
    """Published description of a room (scene.json museum.halls[] and museum_rooms build(hall, ctx)).

    Local frame: u forward from the hall's end wall (the drum's outer face, u = 0) into the room,
    v to the right (looking forward), y up from the hall floor. world = origin + u*forward + v*right
    + y*up. yawDegrees rotates a model's local +X onto forward (renderbench node/model yaw)."""
    o = to_world(R_W, floor_y, 0.0, theta)
    f = to_world(1, 0, 0, theta); r = to_world(0, 0, 1, theta)
    rnd = lambda v: [round(x, 5) for x in v]
    return {"id": hall_id, "title": title, "thetaDegrees": round(math.degrees(theta), 4), "origin": rnd(o),
            "forward": rnd(f), "right": rnd(r), "up": [0, 1, 0], "yawDegrees": round(-math.degrees(theta), 4),
            "floorY": round(floor_y, 5), "size": {"width": 2 * half_width, "depth": depth, "height": height},
            "door": {"center": rnd(to_world(A.R_OUT, floor_y, 0.0, theta)), "width": door_w, "height": door_h}}


class RoomContext:
    """What a museum_rooms/<id>.py module may use to add content to its hall (see museum_rooms/__init__.py).

    Coordinates passed to add/light/camera are hall-local (u, y, v); materials are a shared key
    ("floor", "stone", "steel", "chrome", "gold", "wood", "led", "glass", ...) or a dict of
    Scene.mat keyword arguments with a unique "name"."""

    def __init__(self, hall, arch, detail, material_fn, lights, cameras, models, room_nodes):
        self.hall, self._arch, self._detail, self._M = hall, arch, detail, material_fn
        self._lights, self._cameras, self._models, self._nodes = lights, cameras, models, room_nodes
        self.theta = math.radians(hall["thetaDegrees"])
        self.out, self.textures = OUT, OUT / "textures"
        self.ms, self.np, self.Tris, self.box, self.arch = ms, np, Tris, box, A

    def local(self, u, y, v):
        """Hall-local -> world position."""
        return to_world(R_W + u, self.hall["floorY"] + y, v, self.theta)

    def yaw(self, extra_degrees=0.0):
        return self.hall["yawDegrees"] + extra_degrees

    def material(self, key, collide=True):
        scene = self._arch if collide else self._detail
        if isinstance(key, dict):
            kw = dict(key); name = kw.pop("name")
            return scene.mat(name, kw.pop("color", (1, 1, 1)), kw.pop("metal", 0.0), kw.pop("rough", 0.5), **kw)
        return self._M(scene, key)

    def add(self, name, mesh, material, u=0.0, y=0.0, v=0.0, yaw=0.0, collide=True, emissive=False):
        """Add a mesh: collide=True -> museum.gltf (walk collision + shadow caster), else detail.gltf (inside a hall: its streamed detail_<hall>.gltf, also a caster and collider; emissive surfaces never cast).
        emissive=True puts it under the room's light switch."""
        scene = self._arch if collide else self._detail
        full = f"{self.hall['id']}_{name}"
        scene.add(full, mesh, self.material(material, collide), self.local(u, y, v), self.yaw(yaw))
        if emissive:
            self._nodes.setdefault(self.hall["id"], set()).add(("museum.gltf" if collide else "detail.gltf", full))
        return full

    def light(self, u, y, v, color=(1.0, 0.95, 0.88), radius=6.0, intensity=2.0, light_id=None):
        """Point light (counts against the baked-shadow budget: keep the whole scene <= 32)."""
        l = dict(position=self.local(u, y, v), color=list(color), radius=radius, intensity=intensity, room=self.hall["id"])
        if light_id:
            l["id"] = f"{self.hall['id']}-{light_id}"
        self._lights.append(l)
        return l

    def camera(self, name, eye, target, fov=60):
        """Still/tour camera from hall-local eye/target (u, y, v)."""
        self._cameras.append(dict(name=name, eye=self.local(*eye), target=self.local(*target), fovYDegrees=fov))

    def model(self, entry, u=0.0, y=0.0, v=0.0):
        """Extra scene.json model entry (path relative to the scene folder), placed at hall-local
        (u, y, v). renderbench model entries support only "translation" and "scale" (no rotation):
        author the asset already facing the hall's forward axis (hall["forward"]) or bake the yaw.
        Set "bake": False for draw-only or animated models (museum.gltf and the halls' streamed detail
        cells collide)."""
        e = dict(entry)
        e.setdefault("translation", self.local(u, y, v))
        self._models.append(e)
        return e


RECIPE_EXTRA = {}   # recipe keys contributed by room modules ({"recipe": {...}} in their returned dict)


def add_room_fixture_lights(arch, detail, room_nodes):
    # Use the same mesh, transform, colour and room switch for the visible slot and its light.
    room_by_node = {node: room for room, nodes in room_nodes.items() for node in nodes}
    room_fixtures = {}
    for model, scene in (("museum.gltf", arch), ("detail.gltf", detail)):
        for name, mesh, material, position, yaw in scene.objects:
            room = room_by_node.get((model, name))
            if room is None or not any(tag in name for tag in ("Led", "NeonStrip", "GuideStrip")):
                continue
            if name.startswith("Hall_gi_CeilLed"):
                continue  # These two slots already have distributed shadow-casting emitters.
            coords = np.asarray(mesh.p)
            low, high = coords.min(axis=0), coords.max(axis=0)
            axis = int(np.argmax(high - low))
            centre = (low + high) / 2
            angle = math.radians(yaw)
            c, sn = math.cos(angle), math.sin(angle)
            ends = []
            for limit in (low, high):
                x, y, z = [limit[k] if k == axis else centre[k] for k in range(3)]
                ends.append([round(position[0] + c * x + sn * z, 4), round(position[1] + y, 4),
                             round(position[2] - sn * x + c * z, 4)])
            ceiling = "CeilLed" in name or "LaneLed" in name
            guide = "GuideStrip" in name
            reach, power = (8.0, 42.0) if ceiling else ((1.1, 0.6) if guide else (3.0, 3.2))
            group = {"type": "tube", "from": ends[0], "to": ends[1], "radius": reach,
                     "intensity": power, "sourceRadius": 0.06,
                     "colors": [scene.materials[material]["emissiveFactor"]]}
            room_fixtures.setdefault(room, []).append(group)
    for index, (room, groups) in enumerate(sorted(room_fixtures.items())):
        region = {
            "min": [min(min(g["from"][k], g["to"][k]) - g["radius"] for g in groups) for k in range(3)],
            "max": [max(max(g["from"][k], g["to"][k]) + g["radius"] for g in groups) for k in range(3)],
        }
        cell = "strata" if room == "lod_gallery" else room
        HALL_LUMA_BLOCKS.append({"namespace": 1000 + index, "switch": room, "cell": "hall-" + cell,
                                 "region": region, "groups": groups})
        FIXTURE_RECEIVER_REGIONS.append(region)


def run_room_module(hall_id, hall, ctx):
    """Import tools/renderbench/museum_rooms/<hall_id>.py if present and call build(hall, ctx), then
    every companion module museum_rooms/<hall_id>__<part>.py (sorted; a second owner's area of the
    same hall). A companion's returned dict is stored as data[<part>]."""
    import importlib
    data = None
    try:
        mod = importlib.import_module(f"museum_rooms.{hall_id}")
        data = mod.build(hall, ctx) if hasattr(mod, "build") else None
        if data and "recipe" in data:
            data = dict(data)
            RECIPE_EXTRA.update(data.pop("recipe"))
    except ModuleNotFoundError as e:
        if e.name not in (f"museum_rooms.{hall_id}", "museum_rooms"):
            raise
    folder = Path(__file__).resolve().parent / "museum_rooms"
    for path in sorted(folder.glob(f"{hall_id}__*.py")):
        part = path.stem[len(hall_id) + 2:]
        extra = importlib.import_module(f"museum_rooms.{path.stem}")
        result = extra.build(hall, ctx) if hasattr(extra, "build") else None
        if result and "recipe" in result:      # top-level renderbench recipe keys (e.g. "vivid")
            result = dict(result)
            RECIPE_EXTRA.update(result.pop("recipe"))
        if result:
            data = dict(data or {})
            data[part] = result
    return data


# ----------------------------------------------------------------------------------- build

# Halls with themed content below: (name, theta, floor). Hall 6 (animation + range, A.HALL_*[5])
# is a shell only; its content and the long LOD gallery of hall 5 come from museum_rooms/<id>.py.
HALL_IDS = {"materials": "materials", "light": "light", "gi": "gi", "glass": "glass", "strata": "lod_gallery", "anim": "range"}
HALLS = [  # (theta, floor) — one per half turn along the ramp
    ("materials", 0.0, 0.0),
    ("light", math.pi, RISE * 0.5),
    ("gi", 0.0, RISE),
    ("glass", math.pi, RISE * 1.5),
    ("strata", 0.0, RISE * 2),
]


TERRA_NEAR = dict(rings=181, angles=720, stepM=2.0)      # polar grid of the authored ground for the terra host


def write_terra_near_ground(path):
    """The meadow/plaza ground as the TerraWeave host sees it (apps/renderbench/BenchTerra.h): float32 metres,
    ring-major, sampled from the landscape MESH (piecewise linear between its rings and angle steps), so trees
    stand on the drawn ground and Horizon welds its far terrain to the rim."""
    hill, rings, n_ang = A.landscape.hill, A.landscape.rings, A.landscape.n_ang
    R, NA, step = TERRA_NEAR["rings"], TERRA_NEAR["angles"], TERRA_NEAR["stepM"]
    out = np.zeros((R, NA), np.float32)
    for j in range(NA):
        a = TAU * j / NA
        k = a / TAU * n_ang; k0 = int(math.floor(k)) % n_ang; ta = k - math.floor(k)
        a0, a1 = TAU * k0 / n_ang, TAU * (k0 + 1) / n_ang
        for i in range(R):
            r = i * step
            if r <= rings[0]:
                out[i, j] = A.GROUND_Y
                continue
            r = min(r, rings[-1])
            q = max(n for n in range(len(rings) - 1) if rings[n] <= r)
            ra, rb = rings[q], rings[min(q + 1, len(rings) - 1)]
            tr = 0.0 if rb == ra else (r - ra) / (rb - ra)
            lo = hill(ra, a0) * (1 - ta) + hill(ra, a1) * ta
            hi = hill(rb, a0) * (1 - ta) + hill(rb, a1) * ta
            out[i, j] = lo * (1 - tr) + hi * tr
    out.tofile(path)


TERRAIN_PBR = ("grass_basecolor_repeat.png", "forest_floor_basecolor_repeat.png", "granite_rock_basecolor_repeat.png",
               "snow_basecolor_repeat.png")


def terra_ground_material():
    """Decode terrain layer weights with the optional PBR pack or the built-in landscape palette."""
    import shutil
    import terra_ground_graph
    src = os.environ.get("AIVERSE_MUSEUM_TERRAIN_PBR", "")
    if not src or not all(os.path.isfile(os.path.join(src, f)) for f in TERRAIN_PBR):
        terra_ground_graph.write(OUT / "terra-ground-graph.json")
        return {"graph": "terra-ground-graph.json"}
    dst = OUT / "terra-pbr"
    dst.mkdir(parents=True, exist_ok=True)
    for f in TERRAIN_PBR:
        shutil.copyfile(os.path.join(src, f), dst / f)
    g, f_, r, sn = ("terra-pbr/" + f for f in TERRAIN_PBR)
    terra_ground_graph.write(OUT / "terra-ground-graph.json", grass=g, forest=f_, rock=r, snow=sn)
    return {"graph": "terra-ground-graph.json"}


SEA_LEVEL = -3.5


OCEAN_FAR = 24000


def ocean_floor():
    # The physical sky replaces pixels without opaque depth. Continue the
    # submerged terrain under the ocean beyond the last detailed island tile.
    floor = A.Tris()
    r, y = OCEAN_FAR * 1.1, -44.0
    floor.quad((-r, y, -r), (-r, y, r), (r, y, r), (r, y, -r), (0, 1, 0))
    return floor


def ocean_recipe():
    return {"surfaces": [{
        "id": 1, "kind": "ocean", "shape": "infinite", "surfaceY": SEA_LEVEL, "bottomY": -200,
        "oceanLod": "rings", "oceanPatchRadius": OCEAN_FAR, "oceanInnerCell": 4, "oceanInnerCells": 16,
        "lod": "medium", "rippleTileGrid": 4,
        "style": {"deepColor": [0.025, 0.24, 0.34], "absorption": 0.065, "depthTint": 0.85, "opacity": 0.98}
    }]}


def terra_recipe():
    """Staggered rock formations with open sea between them, all on one submerged terrain."""
    peaks = []
    for x, z, rx, rz, height in (
        (-340, -740, 225, 160, 175), (-220, -770, 145, 118, 108), (360, -1020, 265, 175, 230),
        (530, -960, 180, 120, 135), (495, -230, 95, 82, 78), (820, 285, 188, 250, 215),
        (870, 445, 155, 185, 128), (250, 860, 200, 150, 135), (-475, 675, 230, 165, 170),
        (-580, 615, 155, 120, 90), (-990, -125, 190, 280, 255), (-945, 50, 145, 170, 120)
    ):
        peaks.append({"xCm": x * 100, "zCm": z * 100, "radiusXcm": rx * 100, "radiusZcm": rz * 100,
                      "heightCm": height * 100, "shearPermille": 0,
                      "morphology": "cragged_massif" if height > 130 else "ridged_massif"})
    species = [{"id": 1, "preset": "oak", "weight": 3}, {"id": 2, "preset": "birch", "weight": 3},
               {"id": 3, "preset": "maple", "weight": 2}, {"id": 4, "preset": "pine", "weight": 2},
               {"id": 5, "preset": "fir", "weight": 1}]
    for sp in species:
        sp["biomeMask"] = 0b0111110          # every land biome but Alpine: bare rock and snow above the tree line
        sp["maxSlopePermille"] = 700
    return {
        "nearGround": dict(file="terra-near.bin", **TERRA_NEAR),
        "terrain": {"seed": 31, "baseHeightCm": -2700, "reliefCm": 850, "basePeriodCm": 17000, "octaves": 5},
        "peaks": peaks, "blendM": 75,
        # Inside the drum (atrium, ramp, halls' doors) the landscape is never visible: not submitted at all
        # (terra-9: +40 M triangles and ~2x GPU in indoor views). Closed halls come from interiorVolumes.
        "hiddenInside": [{"center": [0.0, 0.0], "radius": round(A.R_W, 3), "y": [-2.0, round(A.ROOF_TOP - 0.4, 3)]}],
        "terrainTiles": {"cellM": 224, "resolution": 65, "extentM": 1344},
        "material": terra_ground_material(),
        "treeLineMinCm": int((SEA_LEVEL + 1.5) * 100),
        "canopyShadow": {"heightM": 0, "radiusM": 132},
        "terraweaveForest": {
            "terrainSeed": 31, "biomeSeed": 32, "scatterSeed": 33, "seaLevelCm": int(SEA_LEVEL * 100),
            "spacingCm": 780, "densityPermille": 560, "chunkSizeCm": 6400, "radiusChunks": 2, "maxResidentChunks": 32,
            "highRangeCm": 3000, "mediumRangeCm": 14200, "lowRangeCm": 15000, "cullRangeCm": 16000,
            "farDensityPermille": 650, "impostorBlendWidthCm": 800, "treeGeometry": "merged",
            "exclusions": [[-6400, -6400, 6400, 6400], [2100, -700, 7300, 700]],   # + the light corridor wing
            "botanicalTextures": "terra/textures", "species": species},
    }


def build(with_strata=True):
    wood = ms.wood(); plas = ms.plaster(); brush = ms.brushed()
    conc = mt.polished_floor()                                   # clean polished concrete, 4 m tile
    blocks = mt.concrete_panels("ties", "blocks")                # regular cone tie-hole grid
    blocks_dark = mt.concrete_panels("dark", "blocks_dark")      # plugged ties
    blocks_studs = mt.concrete_panels("studs", "blocks_studs")   # domed chrome caps
    scuff, walkway = mt.scuff_decal(), mt.walkway_decal()        # wear lives in decals, placed where people walk
    grass_tex, paving, paving_n = mt.ground_tiles()
    roof_tex = mt.roof_deck()                                   # dry roof concrete with a few rain puddles
    veneer = mt.wood_veneer()                                   # teak veneer leaves for the wood-panelled wall (own RNG)
    teak = mt.wood_tileable()                                   # seamless teak for furniture, 1 tile per metre (own RNG)
    # Light wear on handled things only: bench tops (few marks, clustered), brushed steel rail.
    apply_wear(wood[0], wood[1], wood[2], seed=12, count=45, rough_add=0.2, light=0.08, depth=2, dents=8, length=(0.01, 0.08), width=(0.6, 1.2))
    apply_wear(None, brush[0], brush[1], seed=13, count=120, rough_add=0.15, depth=1.5, length=(0.01, 0.08), width=(0.6, 1.0))
    worn_chrome = wear_orm("worn_chrome_orm", 0.05, 1.0, 16, 320)
    worn_gold = wear_orm("worn_gold_orm", 0.16, 1.0, 17, 500)
    worn_mirror = wear_orm("worn_mirror_orm", 0.03, 1.0, 18, 350)
    arch, detail = Scene(), Scene()
    lights, cameras, signs, mirrors = [], [], [], []
    extra_cameras = []                       # appended last: earlier camera indices stay stable

    # Materials shared by both glTFs (each file keeps its own table).
    def M(s, key):
        table = {
            "floor": lambda: s.mat("PolishedConcrete", (1, 1, 1), 0, 1, albedo=conc[0], ormt=conc[1], normal=conc[2], nscale=0.6),
            "scuff": lambda: s.mat("WearScuff", (1, 1, 1), 0, 0.7, albedo=scuff, blend=True),
            "walkway": lambda: s.mat("WearWalkway", (1, 1, 1), 0, 0.7, albedo=walkway, blend=True),
            "frame": lambda: s.mat("DoorFrame", (0.11, 0.105, 0.1), 0.6, 0.38),
            "meadow": lambda: s.mat("Meadow", (0.25, 0.37, 0.17), 0, 0.95, albedo=grass_tex),
            "roof": lambda: s.mat("RoofConcrete", (1, 1, 1), 0, 1, albedo=roof_tex[0], ormt=roof_tex[1], normal=roof_tex[2], nscale=1.0),
            "paving": lambda: s.mat("Paving", (1, 1, 1), 0, 0.8, albedo=paving, normal=paving_n, nscale=0.7),
            "switch": lambda: s.mat("SwitchPlate", (0.86, 0.85, 0.82), 0, 0.35),
            "star": lambda: s.mat("DarkRoomStar", (0.02, 0.02, 0.02), 0, 1, emissive=[0.75, 0.82, 1.0], strength=2.5),
            "glow": lambda: s.mat("DarkRoomGlow", (0.02, 0.02, 0.02), 0, 1, emissive=[1.0, 0.55, 0.25], strength=1.2),
            "plaster": lambda: s.mat("Plaster", (1, 1, 1), 0, 1, albedo=plas[0], ormt=plas[1], normal=plas[2], nscale=0.5),
            "white": lambda: s.mat("GalleryWhite", (0.72, 0.71, 0.69), 0, 0.85),
            "blocks": lambda: s.mat("ConcreteBlocks", (1, 1, 1), 0, 1, albedo=blocks[0], ormt=blocks[1], normal=blocks[2], nscale=1.0, occlusion=True),
            "blocksDark": lambda: s.mat("ConcreteBlocksDark", (1, 1, 1), 0, 1, albedo=blocks_dark[0], ormt=blocks_dark[1], normal=blocks_dark[2], nscale=1.0, occlusion=True),
            "blocksStuds": lambda: s.mat("ConcreteStuds", (1, 1, 1), 0, 1, albedo=blocks_studs[0], ormt=blocks_studs[1], normal=blocks_studs[2], nscale=1.0, occlusion=True),
            "led": lambda: s.mat("LedStrip", (0.9, 0.9, 0.9), 0, 1, emissive=[1.0, 0.96, 0.9], strength=8),
            "railglass": lambda: s.mat("RailingGlass", (0.1, 0.16, 0.16), 0, 0.02, alpha=0.14, blend=True),
            "dark": lambda: s.mat("Charcoal", (0.05, 0.05, 0.055), 0, 0.7),
            "veneer": lambda: s.mat("TeakVeneer", (1, 1, 1), 0, 1, albedo=veneer[0], ormt=veneer[1], normal=veneer[2], nscale=1.0, occlusion=True),
            # Furniture teak (plinth, benches, blocks): the seamless tile at 1 per metre on every face, matching the
            # veneer wall instead of the old 5-plank texture stretched over 2.9 m (owner 2026-11-30: "stretched").
            "wood": lambda: s.mat("Teak", (1, 1, 1), 0, 1, albedo=teak[0], ormt=teak[1], normal=teak[2], nscale=1.0, occlusion=True),
            "steel": lambda: s.mat("BrushedSteel", (0.78, 0.78, 0.79), 1, 1, ormt=brush[0], normal=brush[1], nscale=0.6),
            "chrome": lambda: s.mat("Chrome", (0.95, 0.95, 0.95), 1, 1, ormt=worn_chrome),
            "gold": lambda: s.mat("PolishedGold", (1.0, 0.766, 0.336), 1, 1, ormt=worn_gold),
            "copper": lambda: s.mat("BrushedCopper", (0.955, 0.638, 0.538), 1, 1, ormt=brush[0], normal=brush[1], nscale=0.7),
            "lacquer": lambda: s.mat("RedLacquer", (0.62, 0.035, 0.03), 0, 0.12),
            "ceramic": lambda: s.mat("WhiteCeramic", (0.86, 0.85, 0.82), 0, 0.28),
            "rubber": lambda: s.mat("BlackRubber", (0.025, 0.025, 0.027), 0, 0.72),
            "jade": lambda: s.mat("Jade", (0.12, 0.42, 0.28), 0, 0.22),
            "red": lambda: s.mat("CornellRed", (0.63, 0.06, 0.05), 0, 0.9),
            "green": lambda: s.mat("CornellGreen", (0.12, 0.45, 0.09), 0, 0.9),
            "mirror": lambda: s.mat("Mirror", (0.97, 0.97, 0.97), 1, 1, ormt=worn_mirror),
            "glass": lambda: s.mat("ClearGlass", (0.16, 0.2, 0.22), 0, 0.02, alpha=0.18, blend=True),
            "amber": lambda: s.mat("AmberGlass", (0.45, 0.16, 0.02), 0, 0.03, alpha=0.32, blend=True),
            "teal": lambda: s.mat("TealGlass", (0.02, 0.3, 0.32), 0, 0.03, alpha=0.3, blend=True),
            "violet": lambda: s.mat("VioletGlass", (0.25, 0.05, 0.4), 0, 0.03, alpha=0.3, blend=True),
            "soil": lambda: s.mat("Soil", (0.09, 0.06, 0.04), 0, 0.95),
            "stone": lambda: s.mat("Travertine", (0.55, 0.5, 0.43), 0, 0.6),
            "softbox": lambda: s.mat("Softbox", (0.9, 0.9, 0.9), 0, 1, emissive=[1.0, 0.94, 0.86], strength=6),
            "neonC": lambda: s.mat("NeonCyan", (0.02, 0.05, 0.06), 0, 0.4, emissive=[0.15, 0.85, 1.0], strength=14),
            "neonM": lambda: s.mat("NeonMagenta", (0.06, 0.02, 0.05), 0, 0.4, emissive=[1.0, 0.15, 0.7], strength=14),
            "neonA": lambda: s.mat("NeonAmber", (0.06, 0.04, 0.02), 0, 0.4, emissive=[1.0, 0.55, 0.12], strength=14),
            "lamp": lambda: s.mat("LampPanel", (0.9, 0.9, 0.9), 0, 1, emissive=[1.0, 0.95, 0.88], strength=8),
        }
        return table[key]()

    # --- atrium architecture (museum_arch: shared angle grid, watertight, smooth normals) ---
    # One-sided shell geometry: two-sided materials make it cast the sun shadow (only the oculus
    # lets the sun in; before, the roof and hall ceilings were skipped by the sun shadow pass).
    shell_m = lambda key: arch.two_sided(M(arch, key))
    arch.add("AtriumFloor", A.atrium_floor(), M(arch, "floor"))
    arch.add("DrumWall", A.drum(), shell_m("blocks"))
    slab, roof_deck, parapets = A.roof()
    # The wet deck uses the material roughness, screen-space reflections and the rooftop probe.
    arch.add("RoofUnderside", slab, shell_m("white"))
    arch.add("RoofDeck", roof_deck, M(arch, "roof"))
    arch.add("RoofParapets", parapets, M(arch, "blocks"))
    r = A.ramp()
    arch.add("RampDeck", r["deck"], M(arch, "floor"))
    arch.add("RoofStair", r["stair"], M(arch, "floor"))
    arch.add("RampUnder", r["under"], M(arch, "white"))
    arch.add("RampKerb", r["kerb"], M(arch, "blocks"))
    arch.add("RampRail", r["rail"], M(arch, "steel"))
    detail.add("RampGlass", r["glass"], M(detail, "railglass"))
    detail.add("HandrailLed", r["led"], M(detail, "led"))
    # Follow the same nosing line as the LED mesh, including the roof stair.
    # One short tube per chord keeps the curved light continuous around the rail.
    rail_radius = A.R_IN + 0.18
    sections = math.ceil((A.RAMP_END - A.RAMP_START) * rail_radius / 1.2)
    rail_points = []
    for i in range(sections + 1):
        angle = A.RAMP_START + (A.RAMP_END - A.RAMP_START) * i / sections
        rail_points.append(A.polar(rail_radius, angle, A.top_line(angle) + 0.94))
    for start in range(0, sections, 8):
        pts = rail_points[start:start + 9]
        reach = 1.65
        region = {"min": [min(p[k] for p in pts) - reach for k in range(3)],
                  "max": [max(p[k] for p in pts) + reach for k in range(3)]}
        HALL_LUMA_BLOCKS.append({"namespace": 300 + start, "region": region,
            "groups": [{"type": "tube", "from": a, "to": b, "radius": reach,
                        "intensity": 2.0, "sourceRadius": 0.055, "colors": [[1.0, 0.96, 0.90]]}
                       for a, b in zip(pts, pts[1:])]})
    for th, fy, half, height, kind in A.doors():                 # clean reveals + thresholds
        frame, sill = A.portal(th, fy, half, height)
        tag = f"{kind}{int(round(math.degrees(th)))}_{fy:g}"
        arch.add(f"Portal_{tag}", frame, M(arch, "frame"))
        arch.add(f"Threshold_{tag}", sill, M(arch, "stone"))
    # Planter in the centre: stone rim, soil; the TerraWeave tree and grass stand on it.
    stone, soil = A.planter()
    arch.add("Planter", stone, M(arch, "stone"))
    arch.add("PlanterSoil", soil, M(arch, "soil"))
    # Vertical LED slots in the drum wall between the doors, broken where the ramp passes.
    for k in range(10):
        a = TAU * (k + 0.5) / 10 + 0.12
        if min(abs((a - th + math.pi) % TAU - math.pi) for th, *_ in A.doors()) < 0.35:
            continue
        for j, (y0, y1) in enumerate(A.drum_led_spans(a)):
            detail.add(f"DrumLed{k}_{j}", box(0.04, y1 - y0, 0.02), M(detail, "led"),
                       [(R_OUT - 0.012) * math.cos(a), (y0 + y1) / 2, (R_OUT - 0.012) * math.sin(a)], -math.degrees(a) - 90)
            # The emissive strip is visible directly. These short-range Luma sources wash
            # the concrete and ramp; keep their extent clear of the decks at both ends.
            x, z = (R_OUT - 0.18) * math.cos(a), (R_OUT - 0.18) * math.sin(a)
            reach = 1.4
            region = {"min": [x - reach, y0 - reach, z - reach],
                      "max": [x + reach, y1 + reach, z + reach]}
            HALL_LUMA_BLOCKS.append({"namespace": 100 + 10 * k + j, "region": region,
                "groups": [{"type": "pulse", "from": [x, y0 + 0.12, z], "to": [x, y1 - 0.12, z],
                            "count": max(2, math.ceil((y1 - y0) / 0.38)), "floor": 1.0,
                            "waveSpeed": 0.0, "radius": reach, "intensity": 0.65,
                            "sourceRadius": 0.15, "shadows": True, "colors": [[1.0, 0.96, 0.90]]}]})
            HALL_LUMA_REGIONS.append(region)
    # Benches around the planter.
    benches = []
    for k in range(4):
        a = TAU * (k + 0.5) / 4
        pos = [6.2 * math.cos(a), 0.225, 6.2 * math.sin(a)]
        arch.add(f"Bench{k}", box(2.4, 0.45, 0.6), M(arch, "wood"), pos, -math.degrees(a) - 90)
        benches.append((pos, a))
    patches, walk_line = A.wear_decals(benches)
    detail.add("WearPatches", patches, M(detail, "scuff"))
    detail.add("WearWalkway", walk_line, M(detail, "walkway"))

    # --- halls: shells (door reveals come from museum_arch.portal), lamps, signs, content ---
    signs_text = {
        "materials": ("Hall 1 · PBR Materials", ["glTF metallic-roughness, normal and ORM maps.",
                      "Chrome, gold, copper, lacquer, ceramic, walnut and steel.", "Polished concrete reflects the exhibits using SSR."], (230, 180, 90)),
        "light": ("Hall 2 · Luma Lighting", ["Up to 4,096 GPU lights with GGX shading.", "Each lamp casts a traced shadow.",
                  "Their coloured shadows overlap on the walls and floor."], (120, 160, 255)),
        "gi": ("Hall 3 · Dynamic GI", ["LUMA simulates one bounce of diffuse light.", "Light from the red and green walls tints",
               "the white blocks in this Cornell box."], (220, 70, 60)),
        "glass": ("Hall 4 · Glass and Mirrors", ["Transparent materials and Fresnel reflections.", "Mirrors and screen-space reflections (SSR).",
                  "Tinted glass stands on a mirrored floor."], (90, 200, 210)),
        "strata": ("Hall 5 · STRATA and LOD", ["Each virtual sculpture has 0.3–0.6 million triangles.", "In the gallery behind them, compare levels of detail",
                   "at distances from 2 to 35 metres."], (180, 120, 255)),
        "anim": ("Hall 6 · Animation and Range", ["See animated characters and their walking cycles.", "Beyond the firing line is a 30-metre range",
                 "with side walls and a backstop."], (240, 140, 60)),
        "atrium": ("Atrium", ["Sunbeams enter through the oculus.", "An Arbor oak grows among TerraWeave grasses.",
                   "Follow the ramp to the halls and terrace."], (120, 200, 120)),
        "corridor": ("Luma Light Corridor", ["1,000 moving coloured lights, evaluated on the GPU.", "LumaWeave computes each light without sampling noise.",
                     "The 16 central lamps cast shadows."], (255, 120, 40)),
        "darkroom": ("Dark Room", ["Step inside and give your eyes a few seconds to adjust.", "As exposure changes, dim details emerge.",
                     "The atrium will look bright when you step back out."], (150, 150, 170)),
        "roofexit": ("Roof Access", ["Take the stairs to the roof above the atrium.", "Look past the coastal trees to see",
                     "rocky islands rising from the ocean."], (120, 190, 240)),
        "sky": ("Rooftop Sky", ["PRISMA renders the sky and clouds.", "Look through the oculus into the atrium below.",
                "NEREID renders the ocean around the islands."], (120, 190, 240)),
        "welcome": ("AIVERSE Museum", ["Click to capture the mouse. Use WASD to walk.", "Hold Shift to run. Press Space to jump.",
                    "F to fly, E/Q to rise or descend, Esc to release."], (240, 240, 240)),
    }

    def sign(name, pos, facing_deg, scene=arch):
        title, lines, accent = signs_text[name]
        uri = sign_texture(name, title, lines, accent)
        mi = scene.mat(f"Sign_{name}", (0.02, 0.02, 0.02), 0, 0.6, albedo=uri, emissive=[1, 1, 1], strength=1.6,
                       emissive_tex=uri)
        panel = Tris()
        w, h = 2.4, 1.35
        panel.quad([-w / 2, -h / 2, 0], [w / 2, -h / 2, 0], [w / 2, h / 2, 0], [-w / 2, h / 2, 0], [0, 0, 1],
                   ((0, 1), (1, 1), (1, 0), (0, 0)))
        frame = A.sign_frame(w, h, .06, .05)
        scene.add(f"Sign_{name}", panel, mi, pos, facing_deg)
        back = [pos[0] - 0.03 * math.sin(math.radians(facing_deg)), pos[1], pos[2] - 0.03 * math.cos(math.radians(facing_deg))]
        scene.add(f"SignFrame_{name}", frame, M(scene, "dark"), back, facing_deg)
        signs.append(name)

    def facing_center_deg(theta):
        # Panel normal +Z rotated by yaw a -> (sin a, 0, cos a); face the atrium axis: -(cos t, sin t).
        return math.degrees(math.atan2(-math.cos(theta), -math.sin(theta)))

    def veneer_wall(th, fy, ua, ub, v_wall, gap=0.008, thick=0.025, leaves=4):
        """Floor-to-ceiling teak leaves (0.6 m) on the hall wall at local v = v_wall, with shadow gaps
        (owner reference 2026-11-30). Each leaf maps one whole leaf of the veneer texture (no vertical
        repeat); neighbours take different leaves, every other one mirrored like a slip-matched set."""
        m = Tris(); pw = mt.VENEER_PANEL_W; hgt = ROOM_H - 0.012
        n = int(round((ub - ua) / pw)); u0 = (ua + ub) / 2 + n * pw / 2  # centred run, leaf 0 at the high-u end
        vf = v_wall - 0.004 - thick                                       # front face; the room is at v < vf
        P = lambda u, y, v: to_world(u, fy + y, v, th)
        N = lambda nu, nv: to_world(nu, 0, nv, th)
        def face(pts, nrm, uv):
            a, b, c = (np.array(q) for q in pts[:3])
            if float(np.dot(np.cross(b - a, c - a), nrm)) < 0:
                pts, uv = pts[::-1], uv[::-1]
            m.quad(*pts, nrm, uv)
        for i in range(n):
            hi, lo = u0 - i * pw - gap / 2, u0 - (i + 1) * pw + gap / 2
            leaf = (i * 3) % leaves; s0, s1 = leaf / leaves, (leaf + 1) / leaves
            if i % 2: s0, s1 = s1, s0                                      # mirrored leaf
            y0, y1 = 0.006, hgt
            # Viewer faces +v: their right is -u, so texture u runs from the high-u edge to the low-u one.
            face([P(hi, y0, vf), P(lo, y0, vf), P(lo, y1, vf), P(hi, y1, vf)], N(0, -1),
                 ((s0, 1), (s1, 1), (s1, 0), (s0, 0)))
            # Edges keep the leaf's scale (owner 2026-11-30: no stretched texture): the 25 mm sides take a 25 mm
            # strip of the leaf at full height, top and bottom a 25 mm band across it.
            du = (thick / pw) / leaves * (1 if s1 > s0 else -1)
            dv = thick / hgt
            e = (s0, 1), (s0 + du, 1), (s0 + du, 0), (s0, 0)
            for uu, nu in ((hi, 1), (lo, -1)):
                face([P(uu, y0, vf), P(uu, y0, v_wall), P(uu, y1, v_wall), P(uu, y1, vf)], N(nu, 0), e)
            face([P(hi, y1, vf), P(lo, y1, vf), P(lo, y1, v_wall), P(hi, y1, v_wall)], [0, 1, 0], ((s0, 0), (s1, 0), (s1, dv), (s0, dv)))
            face([P(hi, y0, vf), P(lo, y0, vf), P(lo, y0, v_wall), P(hi, y0, v_wall)], [0, -1, 0], ((s0, 1), (s1, 1), (s1, 1 - dv), (s0, 1 - dv)))
        return m

    room_marks = []                       # (room, first light, first arch object, first detail object)
    for name, th, fy in HALLS:
        room_marks.append((name, len(lights), len(arch.objects), len(detail.objects)))
        u1 = R_W + A.HALL_DEPTH[[h[0] for h in HALLS].index(name)]          # back wall (hall 5 is long)
        back = (A.CORRIDOR_DOOR_HALF, A.CORRIDOR_DOOR_H) if name == "materials" else None   # door to the light corridor
        shell, fl, ce = A.hall_interior(th, fy, u1, back_door=back)
        wall_m = "blocksDark" if name in ("light", "strata") else ("white" if name == "gi" else "blocksStuds")
        arch.add(f"Hall_{name}_Walls", shell, shell_m(wall_m))
        # Owner 2026-11-30: no mirror floors (hall 4 too: its wall mirror and glass carry the reflections).
        arch.add(f"Hall_{name}_Floor", fl, M(arch, "white" if name == "gi" else "floor"))
        arch.add(f"Hall_{name}_Ceiling", ce, shell_m("white"))
        # Sign on the atrium wall next to the door (+v side), facing the centre.
        a = th + (DOOR_W / 2 + 1.7) / R_OUT
        sign(name, [(R_OUT - 0.08) * math.cos(a), fy + 1.75, (R_OUT - 0.08) * math.sin(a)], facing_center_deg(a))
        # Linear LED slots (after the reference): two ceiling lines that run down the back wall,
        # and broken vertical slots on the side walls. Each slot drives its corresponding tube light.
        yaw = -math.degrees(th)
        for v in (-2.2, 2.2):
            arch.add(f"Hall_{name}_CeilLed{v}", box(u1 - ROOM_U0 - 1.2, 0.02, 0.04), M(arch, "led"),
                     to_world((ROOM_U0 + u1) / 2 + 0.3, fy + ROOM_H - 0.012, v, th), yaw)
            arch.add(f"Hall_{name}_BackLed{v}", box(0.02, ROOM_H - 0.05, 0.04), M(arch, "led"),
                     to_world(u1 - 0.012, fy + (ROOM_H - 0.05) / 2, v, th), yaw)
        for k, (u, y0, y1) in enumerate(((13.0, 0.0, 2.1), (14.6, 1.3, 4.0), (17.4, 0.0, 4.0), (19.6, 0.6, 2.8), (21.0, 2.0, 4.0))):
            for side in (-1, 1):
                if (k + (side > 0)) % 2 and k != 2:
                    continue                                           # staggered, not mirrored
                if name == "materials" and side > 0 and 13.2 < u < 19.2:
                    continue                                           # wood-panelled section of that wall
                arch.add(f"Hall_{name}_WallLed{k}{side}", box(0.04, y1 - y0, 0.02), M(arch, "led"),
                         to_world(u, fy + (y0 + y1) / 2, side * (ROOM_V - 0.012), th), yaw)
        if name == "materials":
            # One feature section (owner 2026-11-30: wood only where it looks good, and matched to the concrete):
            # it starts and ends on the cast-panel joints (1.2 m grid, u = 11 x 1.2 .. 16 x 1.2), two 0.6 m leaves
            # per concrete panel so every second leaf seam continues a concrete joint, and the 8 mm shadow gaps
            # are the width of the concrete V-grooves. Concrete with its LED slots continues on both sides.
            arch.add("Hall_materials_WoodWall", veneer_wall(th, fy, 11 * 1.2, 16 * 1.2, ROOM_V), M(arch, "veneer"))
        if name not in ("light", "gi"):
            for v in (-1, 1):
                off = 1.6 if (name == "materials" and v > 0) else 0.5    # off the teak section: a wash, not a hot spot
                lights.append(dict(position=to_world(17.0, fy + 2.0, v * (ROOM_V - off), th), color=[1.0, 0.95, 0.88], radius=6.5, intensity=2.4))
        W = lambda u, y, v, th=th, fy=fy: to_world(u, fy + y, v, th)
        yaw0 = -math.degrees(th)

        if name == "materials":
            arch.add("Plinth", ms.rounded_box((1.5, 0.55, 5.6), 0.05, 1.0, 1), M(arch, "wood"), W(16.5, 0.275, 0), yaw0)
            for k, key in enumerate(["chrome", "gold", "copper", "lacquer", "ceramic"]):
                detail.add(f"Sphere_{key}", ms.sphere(0.38, 40, 20), M(detail, key), W(16.5, 0.55 + 0.38, -2.1 + 1.05 * k), 0)
            arch.add("SteelCube", ms.rounded_box((0.85,) * 3, 0.05, 1, 1), M(arch, "steel"), W(13.6, 0.425, -2.6), yaw0 + 28)
            arch.add("JadeCube", ms.rounded_box((0.5,) * 3, 0.04, 1, 1), M(arch, "jade"), W(13.2, 0.25, 2.8), yaw0 + 40)
            arch.add("WoodBlock", ms.rounded_box((1.3,) * 3, 0.06, 1.0, 1), M(arch, "wood"), W(20.4, 0.65, 3.6), yaw0 - 12)
            arch.add("RubberBlock", ms.rounded_box((0.8,) * 3, 0.06, 1, 1), M(arch, "rubber"), W(20.4, 1.7, 3.6), yaw0 + 17)
            detail.add("GlassCube", ms.rounded_box((0.95,) * 3, 0.06, 1, 2), M(detail, "glass"), W(14.3, 0.475, 1.2), yaw0 + 24)
            detail.add("NeonCube", ms.rounded_box((0.42,) * 3, 0.04, 1, 2), M(detail, "neonC"), W(13.0, 0.21, 0.2), yaw0 + 12)
            arch.add("Softbox", box(1.4, 0.06, 3.2), M(arch, "softbox"), W(15.0, 3.6, 0), yaw0)
            lights += [dict(position=W(15.2, 3.3, 0), color=[1.0, 0.86, 0.7], radius=9, intensity=4.0),
                       dict(position=W(13.0, 0.45, 0.2), color=[0.15, 0.85, 1.0], radius=2.6, intensity=1.2)]
            cameras.append(dict(name="Hall1-Materials", eye=W(12.2, 1.6, 3.8), target=W(17.0, 0.9, -0.6), fovYDegrees=50))
            extra_cameras.append(dict(name="Hall1-WoodWall", eye=W(13.2, 1.6, -2.8), target=W(17.6, 1.6, 5.4), fovYDegrees=55))
            extra_cameras.append(dict(name="Hall1-WoodClose", eye=W(16.9, 1.5, 4.55), target=W(17.4, 1.45, 5.5), fovYDegrees=50))

        if name == "light":
            for i in range(3):
                for j in range(3):
                    h = 0.6 + 0.5 * ((i + j) % 3)
                    arch.add(f"Pillar{i}{j}", box(0.6, h, 0.6), M(arch, "white"), W(14.5 + 2.6 * i, h / 2, -2.6 + 2.6 * j), yaw0 + 15 * (i - j))
            for k, (key, v) in enumerate((("neonC", -5.4), ("neonM", 5.4))):
                arch.add(f"NeonStrip{k}", box(9.0, 0.08, 0.05), M(arch, key), W(16.5, 2.2, v + (0.03 if v < 0 else -0.03)), yaw0)
            arch.add("NeonStripBack", box(0.05, 0.08, 8.0), M(arch, "neonA"), W(ROOM_U1 - 0.04, 2.6, 0), yaw0)
            for color, (u, v) in zip(([1, 0.12, 0.08], [0.1, 1, 0.2], [0.15, 0.3, 1], [1, 0.6, 0.1], [0.9, 0.1, 1]),
                                     ((14.0, -3.8), (19.0, -3.8), (16.5, 0.0), (14.0, 3.8), (19.0, 3.8))):
                lights.append(dict(position=W(u, 2.6, v), color=color, radius=8, intensity=5.0, shadowResolution=160))
                detail.add("Bulb", ms.sphere(0.07, 12, 6), detail.mat(f"Bulb{len(lights)}", (0.1, 0.1, 0.1), 0, 1,
                           emissive=color, strength=30), W(u, 2.6, v), 0)
            cameras.append(dict(name="Hall2-Luma", eye=W(12.0, 1.7, 0.0), target=W(18.0, 0.6, 0.0), fovYDegrees=55))

        if name == "gi":
            # Cornell box inside the hall: red and green side panels, white back and blocks.
            arch.add("CornellRed", box(7.0, 3.9, 0.08), M(arch, "red"), W(17.5, 1.95, -ROOM_V + 0.05), yaw0)
            arch.add("CornellGreen", box(7.0, 3.9, 0.08), M(arch, "green"), W(17.5, 1.95, ROOM_V - 0.05), yaw0)
            arch.add("TallBlock", box(1.6, 3.0, 1.6), M(arch, "white"), W(19.0, 1.5, -1.8), yaw0 + 18)
            arch.add("ShortBlock", box(1.6, 1.5, 1.6), M(arch, "white"), W(16.4, 0.75, 1.6), yaw0 - 17)
            detail.add("GiSphere", ms.sphere(0.55, 40, 20), M(detail, "ceramic"), W(15.0, 0.55, -2.0), 0)
            # 208 px faces: the tall block's shadow falls far across the red wall (grazing, magnified
            # texels); the static light grid budget (museum_check.py) still holds. sourceRadius 0.35: the
            # ceiling fixture is a panel, not a point - its baked shadow is sharp at the contact and soft away
            # from it (PCSS in LightShaders.h gridVisibility). Only a little weaker (9 -> 8): it is also the
            # dynamic GI's bounce source (the red / green bleeding); the ceiling LED lines (below) add light
            # along the room, so it no longer reads as one central hotspot.
            lights.append(dict(position=W(17.5, 3.55, 0), color=[1.0, 0.92, 0.82], radius=12, intensity=8.0,
                               shadowResolution=208, sourceRadius=0.35))
            # Keep each shadow sample below the ceiling. The LED centres are 6 cm
            # below the slab: a larger source samples through it into the STRATA hall.
            u_a, u_b = ROOM_U0 + 0.9, A.HALL_U1 - 0.9
            box_pts = [W(u, y, v) for u in (ROOM_U0 - 0.3, A.HALL_U1 + 0.3) for y in (-0.3, ROOM_H + 0.3) for v in (-ROOM_V - 0.3, ROOM_V + 0.3)]
            region = {"min": [round(min(p[k] for p in box_pts), 3) for k in range(3)],
                      "max": [round(max(p[k] for p in box_pts), 3) for k in range(3)]}
            HALL_LUMA_BLOCKS.append({"namespace": 31, "switch": "gi", "cell": "hall-gi", "region": region,
                "groups": [{"type": "pulse", "from": [round(x, 3) for x in W(u_a, ROOM_H - 0.06, v)],
                            "to": [round(x, 3) for x in W(u_b, ROOM_H - 0.06, v)], "count": 7, "floor": 1.0,
                            "waveSpeed": 0.0, "radius": 6.5, "intensity": 2.25, "sourceRadius": 0.045,
                            "shadows": True, "colors": [[1.0, 0.95, 0.88]]} for v in (-2.2, 2.2)]})
            HALL_LUMA_REGIONS.append(region)
            cameras.append(dict(name="Hall3-GI", eye=W(11.8, 1.8, 0.0), target=W(18.5, 1.4, 0.0), fovYDegrees=58))

        if name == "glass":
            for k, (key, u, v, s) in enumerate((("glass", 14.5, -2.0, 1.1), ("amber", 16.8, 2.2, 0.9),
                                                ("teal", 19.2, -1.2, 1.3), ("violet", 18.0, 3.6, 0.7))):
                detail.add(f"GlassBlock{k}", ms.rounded_box((s, s * 1.6, s), 0.05, 1, 2), M(detail, key), W(u, s * 0.8, v), yaw0 + 20 * k)
            detail.add("ChromeSphere", ms.sphere(0.6, 40, 20), M(detail, "chrome"), W(16.6, 0.6, -0.4), 0)
            detail.add("GoldSphere", ms.sphere(0.35, 32, 16), M(detail, "gold"), W(14.0, 0.35, 2.4), 0)
            # Honest mirror on the back wall: the engine's planar mirror (recipe "planarMirrors") draws the
            # exact reflection on a 5.6 x 2.8 m rectangle at MIRROR_U. Behind it a polished panel (1 cm back:
            # what shows when the mirror pass is skipped far away) and a steel frame 2 cm proud of the glass.
            mw, mh, my = 5.6, 2.8, 1.9
            mirror_u = ROOM_U1 - 0.06
            arch.add("MirrorBacking", box(0.04, mh, mw), M(arch, "mirror"), W(mirror_u + 0.03, my, 0), yaw0)
            for k, (fy0, fv, fs) in enumerate(((my - mh / 2 - 0.04, 0, (0.08, 0.08, mw + 0.16)), (my + mh / 2 + 0.04, 0, (0.08, 0.08, mw + 0.16)),
                                               (my, -mw / 2 - 0.04, (0.08, mh, 0.08)), (my, mw / 2 + 0.04, (0.08, mh, 0.08)))):
                arch.add(f"MirrorFrame{k}", box(*fs), M(arch, "steel"), W(ROOM_U1 - 0.04, fy0, fv), yaw0)
            mirrors.append({"id": "hall4-wall", "center": [round(x, 4) for x in W(mirror_u, my, 0)],
                            "normal": [round(-math.cos(th), 6), 0.0, round(-math.sin(th), 6)], "up": [0, 1, 0],
                            "size": [mw, mh], "tint": [0.9, 0.9, 0.88], "resolutionScale": 0.75, "maxDistance": 16})
            lights += [dict(position=W(15.0, 3.5, 0), color=[0.95, 0.95, 1.0], radius=9, intensity=2.4)]
            cameras.append(dict(name="Hall4-Glass", eye=W(12.0, 1.3, -3.5), target=W(17.5, 0.8, 1.0), fovYDegrees=52))
            extra_cameras.append(dict(name="Hall4-Mirror", eye=W(15.0, 1.65, 2.4), target=W(21.9, 1.4, -0.9), fovYDegrees=55))

        if name == "strata":
            for k, v in enumerate((-3.2, 0.0, 3.2)):
                arch.add(f"StrataPlinth{k}", box(1.6, 0.8, 1.6), M(arch, "stone"), W(17.5, 0.4, v), yaw0)
            lights += [dict(position=W(15.0, 3.6, 0), color=[1.0, 0.92, 0.84], radius=9, intensity=2.6)]
            cameras.append(dict(name="Hall5-STRATA", eye=W(12.4, 1.7, 0.0), target=W(17.5, 1.3, 0.0), fovYDegrees=60))

    # --- hall 6: animation area + shooting range (shell, sign, base lighting; content: museum_rooms/range.py)
    room_marks.append(("anim", len(lights), len(arch.objects), len(detail.objects)))
    th6, fy6 = A.HALL_ANGLES[5], A.HALL_FLOORS[5]
    rw, rfl, rce, rfit = A.range_hall(th6, fy6)
    arch.add("Hall_anim_Walls", rw, shell_m("blocksStuds"))
    arch.add("Hall_anim_Floor", rfl, M(arch, "floor"))
    arch.add("Hall_anim_Ceiling", rce, shell_m("white"))
    arch.add("Hall_anim_RangeFittings", rfit, M(arch, "blocksDark"))
    a = th6 + (DOOR_W / 2 + 1.7) / R_OUT
    sign("anim", [(R_OUT - 0.08) * math.cos(a), A.deck_height(a) + 1.75, (R_OUT - 0.08) * math.sin(a)], facing_center_deg(a))
    W6 = lambda u, y, v: to_world(R_W + u, fy6 + y, v, th6)
    for v in (-3.5, 3.5):
        arch.add(f"Hall_anim_CeilLed{v}", box(A.RANGE_FRONT - 1.2, 0.02, 0.04), M(arch, "led"), W6(A.RANGE_FRONT / 2, A.HALL_HEIGHT[5] - 0.012, v), -math.degrees(th6))
    for v in (-1.6, 1.6):
        arch.add(f"Hall_anim_LaneLed{v}", box(A.HALL_DEPTH[5] - A.RANGE_FRONT - 1.0, 0.02, 0.04), M(arch, "led"),
                 W6((A.RANGE_FRONT + A.HALL_DEPTH[5]) / 2, A.HALL_HEIGHT[5] - 0.012, v), -math.degrees(th6))
    lights += [dict(position=W6(6.0, 3.0, -3.0), color=[1.0, 0.95, 0.88], radius=8, intensity=2.4),
               dict(position=W6(6.0, 3.0, 3.0), color=[1.0, 0.95, 0.88], radius=8, intensity=2.4)]
    cam6 = dict(name="Hall6-Range", eye=W6(1.2, 1.65, -4.5), target=W6(30.0, 1.0, 0.0), fovYDegrees=60)   # appended last: keeps camera indices

    # Hall exteriors: one shell per hall (raised halls get a bottom), columns under the long gallery.
    ext_specs = [(th, fy, A.HALL_DEPTH[i], A.HALL_HALF[i], A.HALL_HEIGHT[i]) for i, (th, fy) in enumerate(zip(A.HALL_ANGLES, A.HALL_FLOORS))]
    for i, (th, fy, depth, half, hh) in enumerate(ext_specs):
        below = [f2 + h2 for t2, f2, _, _, h2 in ext_specs if abs(t2 - th) < 1e-6 and f2 < fy]
        y0 = max(below) + A.EXT_T if below else A.GROUND_Y - 0.03        # sits on the shell below
        hole = (A.CORRIDOR_DOOR_HALF, A.CORRIDOR_DOOR_H) if i == 0 else None    # hall 1 -> light corridor
        arch.add(f"HallExterior{i + 1}", A.exterior_shell(th, y0, fy + hh + A.EXT_T, -(half + A.EXT_T), half + A.EXT_T,
                                                           R_W + depth + A.EXT_T, bottom=y0 > 0.5, back_hole=hole), M(arch, "blocksDark"))
    th5, fy5 = A.HALL_ANGLES[4], A.HALL_FLOORS[4]
    under5 = A.HALL_FLOORS[2] + A.HALL_HEIGHT[2] + A.EXT_T              # underside of the gallery shell
    for u in (25.5, 33.5, 41.5):                               # columns under the gallery overhang
        for v in (-4.6, 4.6):
            col_h = under5 - A.GROUND_Y
            arch.add(f"GalleryColumn{u:g}_{v:g}", box(0.7, col_h, 0.7), M(arch, "blocksDark"),
                     to_world(u, A.GROUND_Y + col_h / 2, v, th5), -math.degrees(th5))

    # Atrium signs and the terrace.
    room_marks.append(("atrium", len(lights), len(arch.objects), len(detail.objects)))
    sign("welcome", [1.9, 1.55, 6.3], math.degrees(math.atan2(-1.9, 1.0)))   # beside the spawn, facing it
    arch.add("WelcomeStand", box(0.12, 0.9, 0.12), M(arch, "dark"), [1.93, 0.45, 6.28], 0)
    a = math.pi - (DOOR_W / 2 + 1.7) / R_OUT
    sign("atrium", [(R_OUT - 0.08) * math.cos(a), TOP + 1.75, (R_OUT - 0.08) * math.sin(a)], facing_center_deg(a))
    # Baked cube shadow resolution per light (default pointShadowResolution 128): the central light throws
    # the ramp's shadow 11 m onto the drum wall, the ramp uplights graze the wall, hall 2 and 3 are shadow
    # showcases. Atlas budget 4 M texels (RGBA32F): 256 = 393 k, 176 = 186 k, 144 = 124 k, 128 = 98 k.
    lights += [dict(position=[0, 9.5, 0], color=[1.0, 0.95, 0.85], radius=14, intensity=2.0, shadowResolution=256)]
    for k in range(4):                     # warm uplights in the planter rim and on the ramp
        a = TAU * (k + 0.25) / 4
        lights.append(dict(position=[5.2 * math.cos(a), 0.8, 5.2 * math.sin(a)], color=[1.0, 0.85, 0.65], radius=9, intensity=2.2))
        lights.append(dict(position=[9.5 * math.cos(a), height_at(a + TAU) + 2.8, 9.5 * math.sin(a)], color=[1.0, 0.92, 0.8], radius=8, intensity=1.6,
                           shadowResolution=128))
    cameras += [dict(name="Atrium", eye=[0.0, 1.6, 7.4], target=[0.0, 6.0, 0.0], fovYDegrees=66),
                dict(name="Terrace", eye=[-8.5, TOP + 1.9, 1.2], target=[0.0, 1.5, 0.0], fovYDegrees=62),
                dict(name="Ramp", eye=[9.5 * math.cos(1.25 * math.pi), height_at(1.25 * math.pi) + 1.65, 9.5 * math.sin(1.25 * math.pi)],
                     target=[5.0, 6.5, 5.0], fovYDegrees=62)]
    cameras += extra_cameras

    # --- dark room (eye adaptation): dog-leg corridor off the atrium floor, under the first turn ---
    room_marks.append(("darkroom", len(lights), len(arch.objects), len(detail.objects)))
    th = A.DARK_THETA
    dw, dfl, dce, dshell = A.dark_room()
    arch.add("DarkRoom_Walls", dw, shell_m("blocksDark"))
    arch.add("DarkRoom_Floor", dfl, M(arch, "floor"))
    arch.add("DarkRoom_Ceiling", dce, shell_m("dark"))
    arch.add("DarkRoom_Shell", dshell, shell_m("blocksDark"))
    D = lambda u, y, v: to_world(u, y, v, th)
    yawd = -math.degrees(th)
    arch.add("DarkPlinth", ms.rounded_box((1.0, 0.9, 1.0), 0.03, 0.5, 1), M(arch, "stone"), D(16.0, 0.45, 7.5), yawd + 10)
    detail.add("DarkGoldSphere", ms.sphere(0.3, 40, 20), M(detail, "gold"), D(16.0, 1.2, 7.5), 0)
    arch.add("DarkJade", ms.rounded_box((0.45,) * 3, 0.03, 1, 1), M(arch, "jade"), D(18.6, 0.225, 9.6), yawd + 30)
    arch.add("DarkWood", ms.rounded_box((0.9, 1.6, 0.9), 0.04, 1.0, 1), M(arch, "wood"), D(13.4, 0.8, 9.8), yawd - 20)
    detail.add("DarkGlowLine", box(6.4, 0.025, 0.02), M(detail, "glow"), D(16.0, 0.08, A.DARK_ROOM[3] - 0.012), yawd)
    rng = np.random.default_rng(31)
    stars = Tris()
    for _ in range(90):                     # faint star field on the ceiling: visible once adapted
        u, v = rng.uniform(12.3, 19.7), rng.uniform(4.3, 10.7)
        c = D(u, A.DARK_ROOM_H - 0.004, v); e = rng.uniform(0.008, 0.02)
        stars.quad([c[0] - e, c[1], c[2] - e], [c[0] + e, c[1], c[2] - e], [c[0] + e, c[1], c[2] + e], [c[0] - e, c[1], c[2] + e], [0, -1, 0])
    detail.add("DarkStars", stars, M(detail, "star"))
    lights += [dict(position=D(16.0, 2.7, 7.5), color=[1.0, 0.85, 0.65], radius=4.5, intensity=0.3),
               dict(position=D(19.0, 2.6, 10.2), color=[0.6, 0.7, 1.0], radius=5.0, intensity=0.15)]
    a = th + (A.DARK_DOOR_W / 2 + 1.7) / R_OUT
    sign("darkroom", [(R_OUT - 0.08) * math.cos(a), 1.5, (R_OUT - 0.08) * math.sin(a)], facing_center_deg(a))
    cameras.append(dict(name="DarkRoom", eye=D(12.8, 1.6, 4.6), target=D(17.0, 1.0, 8.6), fovYDegrees=60))

    # --- light corridor behind hall 1 (museum_arch.corridor; moving Luma lights: museum_rooms/corridor.py) ---
    room_marks.append(("corridor", len(lights), len(arch.objects), len(detail.objects)))
    cw, cfl, cce, crev, csill, cshell = A.corridor()
    arch.add("Corridor_Walls", cw, shell_m("blocksDark"))
    arch.add("Corridor_Floor", cfl, M(arch, "floor"))
    arch.add("Corridor_Ceiling", cce, shell_m("white"))
    arch.add("Corridor_Reveal", crev, M(arch, "frame"))
    arch.add("Corridor_Threshold", csill, M(arch, "stone"))
    arch.add("Corridor_Shell", cshell, M(arch, "blocksDark"))
    C = lambda u, y, v: to_world(u, y, v, A.CORRIDOR_THETA)
    # Plaque inside the entrance on the left wall, facing across (+v), read when walking in.
    sign("corridor", C(A.CORRIDOR_U0 + 2.2, 1.75, -A.CORRIDOR_HALF + 0.035), 0.0)

    # --- roof: stair from the terrace, roof deck with parapets around the drum and the oculus ---
    room_marks.append(("roof", len(lights), len(arch.objects), len(detail.objects)))
    a = A.STAIR_START - 0.32
    sign("roofexit", [(R_OUT - 0.08) * math.cos(a), TOP + 1.75, (R_OUT - 0.08) * math.sin(a)], facing_center_deg(a))
    a = A.STAIR_END + 0.42                              # on a stand on the roof, facing the stair head
    sp = A.polar(8.4, a, ROOF_TOP + 1.25)
    face = math.degrees(math.atan2(math.sin(a), -math.cos(a)))
    sign("sky", sp, face)
    arch.add("SkySignStand", box(0.12, 0.6, 0.12), M(arch, "dark"), A.polar(8.4, a, ROOF_TOP + 0.3), 0)
    lights.append(dict(position=A.polar(9.6, (A.STAIR_START + A.hole_start()) / 2, A.top_line((A.STAIR_START + A.hole_start()) / 2) + 2.0),
                       color=[1.0, 0.93, 0.82], radius=7, intensity=1.2))
    a_eye = A.STAIR_END + 0.7
    cameras += [dict(name="Roof", eye=A.polar(9.4, a_eye, ROOF_TOP + 1.65), target=A.polar(-80.0, a_eye - 0.5, ROOF_TOP + 6.0), fovYDegrees=70),
                dict(name="RoofStair", eye=A.polar(9.6, A.STAIR_START - 0.55, TOP + 1.65),
                     target=A.polar(9.4, A.STAIR_START + 0.35, TOP + 3.4), fovYDegrees=64),
                dict(name="Landing-Hall3", eye=A.polar(9.6, 2 * math.pi - 0.75, height_at(2 * math.pi - 0.75) + 1.65),
                     target=to_world(R_W + 0.5, RISE + 1.2, 0.0, 0.0), fovYDegrees=62),
                dict(name="Door-Hall5", eye=A.polar(9.0, 4 * math.pi - 0.55, height_at(4 * math.pi - 0.55) + 1.65),
                     target=to_world(R_OUT, 2 * RISE + 3.6, 0.0, 0.0), fovYDegrees=62),
                dict(name="Oculus", eye=[2.5, ROOF_TOP + 1.65, 7.6], target=[-1.5, ROOF_TOP + 0.5, -2.0], fovYDegrees=66), cam6]
    # Review: the deck at a grazing angle towards the ranges (puddle reflections, masked planar mirror).
    cameras.append(dict(name="Roof-Puddles", eye=A.polar(10.6, a_eye + 1.4, ROOF_TOP + 1.2),
                              target=A.polar(-60.0, a_eye + 1.4, ROOF_TOP + 4.0), fovYDegrees=62))
    room_marks.append(("end", len(lights), len(arch.objects), len(detail.objects)))

    # Every scene light and emissive node belongs to a room (switch data, room hooks).
    emissive_words = ("Led", "Neon", "Softbox", "Bulb", "Stars", "Glow")
    room_nodes = {}
    for i, (room, l0, o0, d0) in enumerate(room_marks[:-1]):
        _, l1, o1, d1 = room_marks[i + 1]
        rid = HALL_IDS.get(room, room)
        for l in lights[l0:l1]:
            l.setdefault("room", rid)
        room_nodes.setdefault(rid, set()).update(
            (f, o[0]) for f, objs in (("museum.gltf", arch.objects[o0:o1]), ("detail.gltf", detail.objects[d0:d1]))
            for o in objs if any(w in o[0] for w in emissive_words))

    # --- halls published for content modules (museum_rooms/<id>.py) and for walk mode ---
    halls = []
    named = [(n, th, fy) for n, th, fy in HALLS] + [("anim", A.HALL_ANGLES[5], A.HALL_FLOORS[5])]
    for i, (name, th, fy) in enumerate(named):
        halls.append(hall_frame(HALL_IDS[name], signs_text[name][0], th, fy, A.HALL_DEPTH[i], A.HALL_HALF[i], A.HALL_HEIGHT[i]))
    halls.append(dict(hall_frame("darkroom", signs_text["darkroom"][0], A.DARK_THETA, 0.0, A.DARK_ROOM[1] - R_W, A.DARK_ROOM[3], A.DARK_ROOM_H,
                                 door_w=A.DARK_DOOR_W, door_h=A.DARK_DOOR_H), note="dog-leg corridor; room rectangle u 0.6..8.6, v 4..11 (local)"))
    cor = hall_frame("corridor", signs_text["corridor"][0], A.CORRIDOR_THETA, 0.0, A.CORRIDOR_U1 - R_W, A.CORRIDOR_HALF,
                     A.CORRIDOR_H, door_w=2 * A.CORRIDOR_DOOR_HALF, door_h=A.CORRIDOR_DOOR_H)
    door_u = R_W + A.HALL_DEPTH[0]                                    # hall 1 back wall (inner face)
    cor["door"]["center"] = [round(x, 5) for x in to_world(door_u, 0.0, 0.0, A.CORRIDOR_THETA)]
    cor["interior"] = {"u": [round(A.CORRIDOR_U0 - R_W, 4), round(A.CORRIDOR_U1 - R_W, 4)],
                       "note": "entered from hall 1 through its back wall; no drum door"}
    # Switch on hall 1's back wall, left of the doorway, facing into hall 1.
    cor["switchAt"] = {"position": [round(x, 4) for x in to_world(door_u - 0.008, 1.1, -(A.CORRIDOR_DOOR_HALF + 0.3), 0.0)],
                       "normal": [-1.0, 0.0, 0.0], "yaw": -90.0}
    halls.append(cor)
    halls[5]["range"] = {"front": [0.0, A.RANGE_FRONT], "lane": [A.RANGE_FRONT, A.HALL_DEPTH[5]], "laneHalfWidth": A.RANGE_LANE_HALF,
                         "firingLine": A.RANGE_FRONT + 0.4, "backstop": [A.HALL_DEPTH[5] - 2.5, A.HALL_DEPTH[5]]}
    halls[4]["strataFront"] = {"u": [5.0, 8.0], "note": "STRATA plinths at u 6.1 (world u 17.5); LOD content from u 10 on"}
    extra_models = []
    for hall in halls:
        ctx = RoomContext(hall, arch, detail, M, lights, cameras, extra_models, room_nodes)
        data = run_room_module(hall["id"], hall, ctx)
        if data:
            hall["data"] = data

    add_room_fixture_lights(arch, detail, room_nodes)

    # --- light switches beside every room entrance (data for walk mode; geometry is draw-only) ---
    per_room = {}
    for l in lights:                                   # stable ids: <room>-<n-th light of the room>
        room = l.setdefault("room", "atrium")
        n = per_room[room] = per_room.get(room, -1) + 1
        l.setdefault("id", f"{room}-{n}")
    switches = []
    for hall in halls:
        th, fy, half = math.radians(hall["thetaDegrees"]), hall["floorY"], hall["door"]["width"] / 2
        a = th - (half + 0.3) / R_OUT
        pos = A.polar(R_OUT - 0.008, a, fy + 1.1)
        yaw = facing_center_deg(a)
        normal = [round(-math.cos(a), 4), 0.0, round(-math.sin(a), 4)]
        rocker = A.polar(R_OUT - 0.016, a, fy + 1.1)
        if "switchAt" in hall:                         # entrance not in the drum (light corridor)
            at = hall.pop("switchAt")
            pos, normal, yaw = at["position"], at["normal"], at["yaw"]
            rocker = [pos[0] + 0.008 * normal[0], pos[1], pos[2] + 0.008 * normal[2]]
        detail.add(f"Switch_{hall['id']}", box(0.086, 0.086, 0.012), M(detail, "switch"), pos, yaw)
        detail.add(f"SwitchRocker_{hall['id']}", box(0.026, 0.048, 0.014), M(detail, "switch"), rocker, yaw)
        switches.append({"id": hall["id"], "position": [round(x, 4) for x in pos], "normal": normal,
                         "lights": [l["id"] for l in lights if l.get("room") == hall["id"]],
                         "emissive": [{"model": f, "node": n} for f, n in sorted(room_nodes.get(hall["id"], ()))], "on": True})

    tris_arch = arch.write(OUT / "museum.gltf")
    moved = split_detail_by_hall(detail)  # streaming: per-hall detail_<hall>.gltf, cells in STREAM_CELLS
    for sw in switches:                   # emissive nodes moved with their hall: name the streamed model id
        for e in sw["emissive"]:
            if e.get("model") == "detail.gltf" and e.get("node") in moved:
                e["model"] = moved[e["node"]]
    tris_detail = detail.write(OUT / "detail.gltf")
    # Surroundings: paved plaza and meadow down to the water (draw-only, not collision).
    land = Scene()
    plaza, meadow = A.landscape()
    land.add("Plaza", plaza, M(land, "paving"))
    land.add("Meadow", meadow, M(land, "meadow"))
    land.add("OceanFloor", ocean_floor(), land.mat("Seabed", (.01, .09, .12), 0, 1))
    land.write(OUT / "landscape.gltf")
    write_terra_near_ground(OUT / "terra-near.bin")

    strata = None
    if with_strata:
        th, fy = HALLS[4][1], HALLS[4][2]
        items = [("idol", sculpture_idol, {"name": "Basalt", "pbrMetallicRoughness": {"baseColorFactor": [0.12, 0.11, 0.1, 1], "metallicFactor": 0, "roughnessFactor": 0.55}}, -3.2, 1.25),
                 ("knot", sculpture_knot, {"name": "Bronze", "pbrMetallicRoughness": {"baseColorFactor": [0.78, 0.5, 0.26, 1], "metallicFactor": 1, "roughnessFactor": 0.3}}, 0.0, 1.0),
                 ("shell", sculpture_shell, {"name": "Marble", "pbrMetallicRoughness": {"baseColorFactor": [0.86, 0.84, 0.8, 1], "metallicFactor": 0, "roughnessFactor": 0.25}}, 3.2, 1.6)]
        instances, counts = [], {}
        for key, fn, material, v, scale in items:
            vv, ff = fn()
            n, height = write_dense_gltf(OUT / "strata" / f"{key}.gltf", vv, ff, material)
            counts[key] = n
            instances.append({"id": key, "model": f"strata/{key}.gltf", "position": to_world(17.5, fy + 0.8, v, th),
                              "rotation": [0, 25.0 * (len(instances) - 1), 0], "scale": [scale] * 3, "strata": True})
        for hall in halls:                    # room modules may add STRATA copies (lod_gallery: data.strataInstances)
            instances += (hall.get("data") or {}).get("strataInstances", [])
        # reflections "main": no planar water here, so the frontier follows the main camera (the
        # default forces the finest clusters whenever reflections are wanted: no visible STRATA LOD).
        strata = {"version": 1, "strata": {"enabled": True, "select": "all", "cooked": "strata/cooked", "reflections": "main"},
                  "instances": instances}
        (OUT / "strata.json").write_text(json.dumps(strata, indent=1))
        strata = dict(strata, triangles=counts)

    return tris_arch, tris_detail, lights, cameras, strata, switches, halls, extra_models, mirrors


def ground_snapshot():
    """Authoring snapshot for aiverse_terraweave_vegetation: a flat 9 x 9 m bed at y = 0.30.
    The grass must stay inside the planter (soil radius 4.30 m, see museum_arch.planter): blade roots
    spread up to the tuft radius (24 cm) from a tuft centre and the tips sweep and lean up to ~35 cm
    outwards, and the cover field is interpolated bilinearly between grid points. So tuft centres end
    at `edge` (cover 0 beyond it on a 25 cm grid; interpolation adds up to one step)."""
    step, cols = 25, 37                       # cm
    origin = -450
    soil, tuft, sweep = 430, 24, 35
    edge = soil - tuft - sweep - step - 10    # 336 cm: last grid point with non-zero cover
    heights, cover = [], []
    for r in range(cols):
        for c in range(cols):
            x, z = origin + c * step, origin + r * step
            heights.append(30)
            d = math.hypot(x, z)
            cover.append(0 if d > edge else (1000 if d > 70 else 300))
    patches = []
    for px in range(3):
        for pz in range(3):
            x0, z0 = origin + 25 + px * 283, origin + 25 + pz * 283
            patches.append({"minX": x0, "minZ": z0, "maxX": x0 + 283, "maxZ": z0 + 283, "blades": 8192})
    # Keep the native thinning and width compensation at both distant LODs.
    # Narrow flowering stems disappear before their heads at gallery distances.
    meadow = {"preset": "meadow", "species": [
        {"preset": "broadBlade", "weightPermille": 620, "halfWidthMm": 15, "basalLeaves": 1},
        {"preset": "meadowFine", "weightPermille": 300, "halfWidthMm": 9, "basalLeaves": 1},
        {"preset": "sedge", "weightPermille": 80, "halfWidthMm": 12, "basalLeaves": 1},
    ]}
    from museum_meadow import field_patches
    patches.extend(field_patches())
    return {"originXcm": origin, "originZcm": origin, "stepCm": step, "columns": cols, "rows": cols,
            "heightCm": heights, "coverPermille": cover, "patches": patches, "meadow": meadow}


def autopilot_route():
    wp = [[-0.6, 5.3], [3.3, 3.9], [5.3, 0.9], [5.2, -2.2], [7.2, -2.6], [9.0, -3.0]]
    phi = -0.15
    while phi <= math.pi + 1e-6:
        wp.append([round(9.5 * math.cos(phi), 3), round(9.5 * math.sin(phi), 3)]); phi += 0.25
    # Into hall 2 over the flat landing; the last point stops short of the first pillar (u 14.5).
    wp += [[-9.6, 0.15], [-12.5, 0.0], [-13.5, 0.0]]
    return [[x, 0, z] for x, z in wp]


def reflection_probes(halls):
    """Engine reflection probes (ReflectionProbes.h): one box-projected probe per room, box = the room
    (world AABB of the published hall frame; the 0.4 m door reveal towards the atrium included), the
    capture point 2.5 m inside the door at 1.8 m, 256 px faces (thin LED strips stay continuous). Glossy floors then reflect their own hall where SSR
    misses (camera looking down: the floor's reflected rays leave the top of the screen) instead of
    the sky hemisphere. The atrium gets its own probe; the dark room uses its room rectangle."""
    out = []
    reveal = R_W - A.R_OUT

    def frame_box(h, u0, u1, v0, v1, y0, y1, at):
        o, f, r = h["origin"], h["forward"], h["right"]
        pts = [[o[k] + u * f[k] + v * r[k] + (y if k == 1 else 0.0) for k in range(3)]
               for u in (u0, u1) for v in (v0, v1) for y in (y0, y1)]
        lo = [round(min(p[k] for p in pts), 3) for k in range(3)]
        hi = [round(max(p[k] for p in pts), 3) for k in range(3)]
        u, y, v = at
        pos = [round(o[k] + u * f[k] + v * r[k] + (y if k == 1 else 0.0), 3) for k in range(3)]
        return lo, hi, pos

    for h in halls:
        size = h["size"]
        if h["id"] == "darkroom":     # dog-leg corridor + room: the room rectangle only (world u 12..20, v 4..11)
            u0, u1, v0, v1 = (A.DARK_ROOM[0] - R_W, A.DARK_ROOM[1] - R_W, A.DARK_ROOM[2], A.DARK_ROOM[3])
            lo, hi, pos = frame_box(h, u0, u1, v0, v1, 0.0, size["height"], ((u0 + u1) / 2, 1.6, (v0 + v1) / 2))
        else:
            half = size["width"] / 2
            lo, hi, pos = frame_box(h, -reveal, size["depth"], -half, half, 0.0, size["height"], (2.5, 1.8, 0.0))
        out.append({"id": "probe-" + h["id"], "boxMin": lo, "boxMax": hi, "position": pos,
                    "blendDistance": 0.5, "resolution": 256})
    # Roof deck: its own probe (the sky of a probe is the clear colour, PhysicalSky is not captured): the
    # puddles reflect the sky and the parapets instead of the constant hemisphere colour.
    out.append({"id": "probe-roof", "boxMin": [-A.R_OUT - 0.5, A.ROOF_TOP - 0.05, -A.R_OUT - 0.5],
                "boxMax": [A.R_OUT + 0.5, A.ROOF_TOP + 40.0, A.R_OUT + 0.5],
                "position": [0.0, round(A.ROOF_TOP + 1.7, 3), -7.6], "blendDistance": 0.3, "resolution": 256})
    # blendDistance 0.3: the roof deck (0.4 m above the box) must not reflect the atrium interior.
    out.append({"id": "probe-atrium", "boxMin": [-A.R_OUT, 0.0, -A.R_OUT], "boxMax": [A.R_OUT, A.WALL_TOP, A.R_OUT],
                "position": [0.0, 2.0, -5.4], "blendDistance": 0.3, "resolution": 256})
    return out


def recipe(tris_arch, lights, cameras, with_strata, switches=(), halls=(), extra_models=(), mirrors=()):
    # At noon the beam through the 4.2 m oculus reaches the tree 15 m below.
    # Morning and evening presets cast longer shadows across the exterior.
    sun = [0.16, 1.0, 0.1]
    r = {
        "id": "aiverse-museum-v1",
        "model": "museum.gltf",
        "width": 1920, "height": 1080, "fovYDegrees": 60, "near": 0.05, "far": OCEAN_FAR,
        "sunDirection": sun, "sunColor": [1.0, 0.93, 0.82], "sunIntensity": 4.5,
        "skyColor": [0.3, 0.33, 0.38], "groundColor": [0.14, 0.13, 0.12],
        "clearColor": [0.55, 0.68, 0.85],
        "fogDensity": 0.00020, "fogColor": [0.74, 0.8, 0.88],
        "cameras": cameras,
        "pointLights": [dict(l, intensity=round(l["intensity"] * LIGHT_SCALE, 3)) for l in lights],
        # Exact planar reflections (engine PlanarMirror): one extra scene pass while a mirror is in view.
        "planarMirrors": list(mirrors),
        # Model pixels reflect through PRISMA's G-buffer SSR only: the forward model SSR would draw every opaque
        # model twice (capture + shaded replay), ~8-11 ms a frame on M3 Ultra at 1080p (fps-1, 2026-11-30).
        "modelReflections": False,
        # Streamed virtual texture (engine ModelVirtualTextureStreaming): the 2048x4096 teak leaves stream as 128 px
        # pages driven by GPU feedback; only a 128 px fallback stays resident. Packed once into scene/.cache/vt.
        "terra": terra_recipe(),
        "nereidWater": ocean_recipe(),
        # Above the highest portal, the enclosed halls no longer light the stair.
        "enclosedLightCells": {"ceiling": max(A.HALL_FLOORS) + A.DOOR_H, "fade": 0.6},
        "virtualTextures": {"materials": [{"material": "TeakVeneer", "image": "textures/veneer_albedo.png"}],
                            # 136 = 128 px interior + 2 x 4 gutter: the 2048 x 4096 leaves are exactly 16 x 32 pages (an
                            # interior that does not divide the image left a padded last column: streaked bars).
                            "pageSize": 136, "gutter": 4, "physicalPages": 256, "fallbackMaxDimension": 128},
        # Local box-projected reflection probes (engine ReflectionProbe), baked after load and after a
        # time-of-day change: SSR misses fall back to the room instead of the sky hemisphere.
        "reflectionProbes": reflection_probes(halls),
        "reflectionProbeBake": {"perFrame": 0, "staticOnly": False},
        "models": [
            {"path": "detail.gltf", "bake": False},
            {"id": "landscape", "path": "landscape.gltf", "bake": False},
            {"id": "terra-tree", "path": "terra/TREE_PLACEHOLDER.gltf", "translation": [0, 0.3, 0], "bake": False, "optional": True},
            {"id": "terra-grass", "path": "terra/GRASS_PLACEHOLDER.gltf", "translation": [0, 0, 0], "bake": False, "optional": True},
        ] + list(extra_models),
        # Per-pixel point lights with baked cube shadows (static museum): full resolution, no temporal
        # noise. Luma's screen-space light buffer is capped at 32-64 k pixels (1/8 of 1080p).
        # "fast": 4x4 tent receiver filter. The 6x6 B-spline + PCSS filter of the six atrium lights
        # around the planter cost ~8 ms at the 40 mm soil camera with no visible difference.
        "staticPointLightGrid": True, "staticPointShadows": True, "pointShadowResolution": 128,
        "pointShadowFilter": "fast",
        "staticLightCellSize": 1.5,
        # The top probe centres stay below the slab, while the GI volume covers its underside.
        "dynamicGI": {"backend": "cpu", "origin": [-22, -2.3, -22], "dimensions": [19, 7, 19], "spacing": 2.5,
                      "samples": 32, "distance": 24, "cascades": 1, "scroll": False, "cpuBudgetMs": 6,
                      "sunDirection": sun, "sunColor": [1.0, 0.93, 0.82], "sunIntensity": 3.2,
                      "skyColor": [0.45, 0.55, 0.7], "skyIntensity": 0.5},
        "volumetricLight": {"enabled": True, "density": 0.05, "anisotropy": 0.65, "maxDistance": 45, "steps": 28,
                            # ambientStart 85: the sky-lit haze is aerial perspective over the landscape; inside a
                            # room (all under 30 m deep from the eye) it was a grey veil that eye adaptation lifted
                            # (the dark room looked foggy, not dark).
                            "tint": [1.0, 0.94, 0.84], "ambient": [0.02, 0.022, 0.026], "ambientDensity": 0.00012,
                            "ambientStart": 85,
                            "altitudeFade": {"start": A.ROOF_TOP - 1.8, "end": A.ROOF_TOP + 1.1, "scale": 0.024}},
        # Far sun cascade re-rendered every other frame (speed-1: the far pass cost ~1.3 ms a frame in the atrium).
        "look": {"waterReflections": False, "shadowSoftness": 0.09, "shadowMapSize": 4096, "sunShadowCascade": 420, "sunShadowCascadeRefresh": 2},
        "postfx": {
            "hdr": "on",
            "physicalSky": {"enabled": True, "clouds": True, "godRays": False, "coverage": 0.35},
            "effects": [
                # Keep contact darkening close to the plinths and avoid grazing-angle self-occlusion.
                {"type": "ambientOcclusion", "radius": 0.42, "intensity": 1.0, "power": 1.1, "bias": 0.075},
                # Eye adaptation (dark room): GPU metering runs only with AIVERSE_PRISMA_AUTO_EXPOSURE=1
                # (run.command sets it for walk/tour); slow to adapt to the dark, faster back to light.
                {"type": "autoExposure", "keyValue": 0.18, "minEV": -2.0, "maxEV": 3.5, "speedUp": 0.9,
                 "speedDown": 2.2, "compensation": -0.3, "centerWeight": 0.4, "centerRadius": 0.45,
                 "highlightRejection": 0.3,
                 # Night, the dark room and a hall with its lights off stay dark: above darkEV the eye takes
                 # only 40 % of each further stop (PRISMA partial dark adaptation). Measured on Metal
                 # (2026-11-30): a lit hall meters at about +3.6 EV (hall 6 portraits: x12.6 over EV 0), so
                 # the pivot sits just below it and lit halls keep almost their exposure.
                 "darkAdaptation": 0.6, "darkEV": 3.0,
                 # speed-1 (walk, Metal): the luminance pyramid was ~4.5 ms a frame; meter every 2nd frame.
                 "meterInterval": 2},
                # One recipe for both SSR paths: this post pass (floors, sees alpha-blended glass) and the
                # forward model SSR (per-material roughness) take maxDistance/thickness/steps from here.
                # Physically based (owner: "almost every surface is a mirror"): the surface G-buffer gives each
                # pixel its own roughness / metallic - full Schlick fresnel from F0 (a dielectric floor reflects
                # ~4 % head-on, more at grazing angles), metals tinted at full strength, roughness-dependent blur
                # (floor 0.3..0.42 -> soft) and fade (none above roughCutoff). The recipe roughness is the floor
                # of the blur only.
                {"type": "screenSpaceReflections", "maxDistance": 18, "steps": 64, "thickness": 0.15,
                 "minNormalY": 0.6, "intensity": 1.0, "fresnel": 1.0, "edgeFade": 0.1, "roughness": 0.08,
                 "surfaceGBuffer": 1, "roughCutoff": 0.7},
            ] + ([{"type": "rayTracedReflections", "mode": "hybrid", "shadowRays": True, "glass": True, "hitAo": True,
                   # The governor reads the whole frame time; the museum frame alone exceeds its default budget
                   # at 1080p, so it would switch RT off in --walk. RT itself costs ~1 ms on M3 (cost sweep).
                   "adaptive": False}]
                 if WITH_RT else []) + [
                # LED strips glow without smearing across the frame (look-1: the ramp handrail drew a white band).
                {"type": "bloom", "threshold": 1.5, "intensity": 0.2},
                {"type": "temporalResolve", "minQuality": "high", "historyWeight": 0.88},
                {"type": "colorGrade", "contrast": 1.1, "saturation": 1.08, "temperature": 0.02},
                {"type": "vignette", "intensity": 0.3},
                {"type": "smaa"}
            ]
        },
        "materialQuality": "high",
        "walk": {"streamDuringStartup": True, "start": [0.0, 0.05, 7.2], "yawDegrees": 180, "eyeHeight": 1.65, "walkSpeed": 3.2, "runSpeed": 6.5,
                 # AIVERSE_WALK_AUTOPILOT=1 (run.command walktest): around the sign and the planter, up the ramp into hall 2.
                 "autopilot": {"waypoints": autopilot_route()},
                 # Light switches at every room entrance (interaction implemented by walk mode):
                 # lights = pointLights[].id, emissive = glTF nodes (model file + node name) to dim.
                 "switches": list(switches)},
        "museum": {"architectureTriangles": tris_arch, "generator": "tools/renderbench/museum_showcase.py",
                   # Room frames (see hall_frame) for content modules, walk mode and tools.
                   "halls": list(halls)},
    }
    if with_strata:
        r["geometryScene"] = "strata.json"
    for key, value in RECIPE_EXTRA.items():
        if key in r:
            raise SystemExit(f"room module recipe key {key!r} collides with the museum recipe")
        r[key] = value
    if HALL_LUMA_BLOCKS:   # room light blocks next to a module's (the corridor's) block, one Luma pass
        ml = r.get("movingLights")
        r["movingLights"] = ([ml] if isinstance(ml, dict) else list(ml or [])) + HALL_LUMA_BLOCKS
        lu = r.setdefault("luma", {"backend": "auto", "quality": "exact", "compose": "staticGrid", "cellSize": 1.0})
        rail_extent = A.R_IN + 2.0
        lu["additionalReceiverRegions"] = [{"min": [-rail_extent, 0, -rail_extent],
                                            "max": [rail_extent, A.ROOF_TOP + 2, rail_extent]}] + FIXTURE_RECEIVER_REGIONS
        reg = lu.get("region")
        lu["region"] = ([reg] if isinstance(reg, dict) else list(reg or [])) + HALL_LUMA_REGIONS
    if "luma" in r:   # speed-5/7: Exact shadow rays dominate hall 3 and corridor views; share them per 2x2 block
        r["luma"]["exactShadowResolution"] = "half"
    add_streaming(r, with_strata)
    r["interiorVolumes"] = interior_volumes()
    return r


# ----------------------------------------------------------------------------------- streaming

HALL_LUMA_BLOCKS = []    # per-room Luma light blocks (recipe movingLights array), e.g. hall 3's LED lines
FIXTURE_RECEIVER_REGIONS = []
HALL_LUMA_REGIONS = []   # their Luma shadow-geometry regions (recipe luma.region array)
STREAM_CELLS = []   # filled by split_detail_by_hall: (hall name, model id, file, bounds, portal)


def hall_bounds(theta, fy):
    """World AABB of a hall (door face at u = ROOM_U0 - 0.35, back wall at its real depth: hall 5 is
    the 38 m LOD gallery)."""
    i = next((k for k, (_, th, f) in enumerate(HALLS) if th == theta and f == fy), None)
    u1, hv, hh = (R_W + A.HALL_DEPTH[i], A.HALL_HALF[i], A.HALL_HEIGHT[i]) if i is not None else (ROOM_U1, ROOM_V, ROOM_H)
    pts = [to_world(u, y, v, theta) for u in (ROOM_U0 - 0.35, u1) for y in (fy, fy + hh) for v in (-hv, hv)]
    return [round(min(p[k] for p in pts), 3) for k in range(3)], [round(max(p[k] for p in pts), 3) for k in range(3)]


def _copy_object(dst, src, obj):
    """Add one object of Scene `src` to Scene `dst` with its material and only the textures it uses."""
    m = json.loads(json.dumps(src.materials[obj[2]]))
    for slot in (m.get("pbrMetallicRoughness", {}), m):
        for key in ("baseColorTexture", "metallicRoughnessTexture", "normalTexture", "emissiveTexture"):
            if key in slot:
                slot[key] = dict(slot[key], index=dst.tex(src.images[slot[key]["index"]])["index"])
    if m["name"] not in dst.mat_index:
        dst.materials.append(m); dst.mat_index[m["name"]] = len(dst.materials) - 1
    dst.add(obj[0], obj[1], dst.mat_index[m["name"]], obj[3], obj[4])


def range_hall_bounds():
    """World AABB of hall 6 (animation + shooting range: 42 m deep, 12 m wide, 4.5 m high)."""
    th, fy = A.HALL_ANGLES[5], A.HALL_FLOORS[5]
    pts = [to_world(u, y, v, th) for u in (R_W - 0.35, R_W + A.HALL_DEPTH[5]) for y in (fy, fy + A.HALL_HEIGHT[5])
           for v in (-A.HALL_HALF[5], A.HALL_HALF[5])]
    return [round(min(p[k] for p in pts), 3) for k in range(3)], [round(max(p[k] for p in pts), 3) for k in range(3)]


def split_detail_by_hall(detail):
    """Move every detail object standing inside a hall into that hall's own glTF (streamed with the
    hall); the rest (atrium: ramp glass, handrail LED) stays in detail.gltf, always resident, and
    keeps only the materials and textures it still uses. Returns {node name: streamed model id} so
    switch emissive references name the model that really holds the node. Hall 6 ("range": posts, mats, signs of
    museum_rooms/range.py) gets its own cell too; its weapons stream with it (WalkRange::stream)."""
    halls = [(name, hall_bounds(th, fy), th, fy) for name, th, fy in HALLS]
    halls.append(("range", range_hall_bounds(), A.HALL_ANGLES[5], A.HALL_FLOORS[5]))
    clo, chi = A.corridor_bounds(0.05)
    clo[0] = round(A.CORRIDOR_U0, 3)        # from the doorway's outer face: hall 1's switch stays in hall 1
    halls.append(("corridor", (clo, chi), A.CORRIDOR_THETA, 0.0))
    moved = {}                              # node name -> streamed model id ("detail-<hall>")
    for name, (lo, hi), th, fy in halls:
        inside = lambda t: all(lo[k] - 0.05 <= t[k] <= hi[k] + 0.05 for k in range(3))
        part = Scene()
        for obj in detail.objects:
            if inside(obj[3]):
                _copy_object(part, detail, obj)
        if not part.objects:
            continue
        file = f"detail_{name}.gltf"
        part.write(OUT / file)
        moved.update((obj[0], f"detail-{name}") for obj in part.objects)
        door = to_world(ROOM_U0 - 0.35, fy, 0, th) if name != "corridor" else to_world(A.CORRIDOR_U0, 0.0, 0.0, th)
        STREAM_CELLS.append((name, f"detail-{name}", file, (lo, hi), (door, to_world(-1, 0, 0, th))))
    in_any_hall = lambda t: any(all(lo[k] - 0.05 <= t[k] <= hi[k] + 0.05 for k in range(3)) for _, (lo, hi), _, _ in halls)
    rest = Scene()
    for obj in detail.objects:
        if not in_any_hall(obj[3]):
            _copy_object(rest, detail, obj)
    detail.images, detail.textures, detail.materials, detail.mat_index, detail.objects = \
        rest.images, rest.textures, rest.materials, rest.mat_index, rest.objects
    return moved


def _interior(theta, u0, u1, v0, v1, y0, y1, door, radius, sky):
    """One renderer interior volume (engine/render/InteriorVolumes.h) over the hall-local box u0..u1, v0..v1,
    y0..y1 (walls and slabs included), doorway at hall-local `door` (u, y, v)."""
    c = to_world((u0 + u1) / 2, (y0 + y1) / 2, (v0 + v1) / 2, theta)
    return {"center": [round(x, 3) for x in c], "halfSize": [round((u1 - u0) / 2, 3), round((y1 - y0) / 2, 3), round((v1 - v0) / 2, 3)],
            "yawDegrees": round(math.degrees(theta), 4), "skyVisibility": sky, "blend": 0.25,
            "portal": {"point": [round(x, 3) for x in to_world(door[0], door[1], door[2], theta)], "radius": radius}}


def interior_volumes():
    """Rooms that see no open sky: the renderer's hemisphere ambient is occluded inside them (owner: a hall with
    its lights off was evenly lit, the dark room was not dark) and let in again near the doorway. Indirect light
    of the dynamic GI and the baked grid is unchanged. Boxes take the walls and slabs (0.25 m) but stop at the
    door face, so the atrium side of the drum is untouched."""
    wall = 0.25
    out = []
    for i, (name, th, fy) in enumerate(HALLS + [("anim", A.HALL_ANGLES[5], A.HALL_FLOORS[5])]):
        u1, hv, hh = R_W + A.HALL_DEPTH[i], A.HALL_HALF[i], A.HALL_HEIGHT[i]
        door = (ROOM_U0 - 0.35, fy + DOOR_H * 0.5, 0.0)
        out.append(_interior(th, ROOM_U0 - 0.2, u1 + wall, -hv - wall, hv + wall, fy - wall, fy + hh + wall, door, 5.0, 0.02))
    # Light corridor behind hall 1 (own door in hall 1's back wall): closed, lit by its moving lights.
    lo, hi = A.corridor_bounds(0.05)
    out.append(_interior(A.CORRIDOR_THETA, A.CORRIDOR_U0, hi[0] + wall, lo[2] - wall, hi[2] + wall, lo[1] - wall, hi[1] + wall,
                         (A.CORRIDOR_U0, 1.5, 0.0), 3.0, 0.02))
    # Dark room (eye adaptation): the dog-leg corridor and the room, no sky at all; a short reach at the door.
    th = A.DARK_THETA
    au0, au1, av0, av1 = A.DARK_A
    bu0, bu1, bv0, bv1 = A.DARK_B
    ru0, ru1, rv0, rv1 = A.DARK_ROOM
    door = (au0, A.DARK_DOOR_H * 0.5, 0.0)
    out.append(_interior(th, au0 + 0.15, max(au1, bu1) + wall, av0 - wall, bv1, -wall, A.DARK_H + wall, door, 2.0, 0.0))
    out.append(_interior(th, ru0 - wall, ru1 + wall, rv0 - wall, rv1 + wall, -wall, A.DARK_ROOM_H + wall, door, 2.0, 0.0))
    return out


def add_streaming(r, with_strata):
    """Recipe "streaming" block (apps/renderbench/BenchStreaming.h): one cell per hall, seen only
    through its door (portal plane). Distances are to the hall box; prefetch early enough that the
    content is resident before it can be seen through the door from the ramp or the atrium."""
    cells = []
    for name, model_id, file, (lo, hi), (door, normal) in STREAM_CELLS:
        # "bake": the hall's exhibits cast the baked point shadows, occlude GI and collide in walk mode
        # (renderbench reads their CPU geometry once at start: apps/renderbench/StreamedStaticGeometry.h);
        # drawing still streams with the cell. Lamp bulbs / LEDs / lit signs (emissive) are not casters.
        r["models"].append({"id": model_id, "path": file, "bake": True})
        # releaseBehind false: the portal plane only gates requests; a resident hall is released by box
        # distance alone (the halls are stacked on shared door planes: stepping or turning near a plane
        # must never release and re-publish one). releaseDelaySeconds: the release condition holds 6 s
        # without a break first (no churn while walking along a threshold).
        cells.append({"id": f"hall-{name}", "bounds": {"min": lo, "max": hi},
                      "portal": {"point": [round(x, 3) for x in door], "normal": [round(x, 3) for x in normal],
                                 "releaseBehind": False},
                      "prefetchDistance": 26, "unloadDistance": 34, "minResidentSeconds": 3,
                      "releaseDelaySeconds": 6, "models": [model_id]})
        # Materials is entered both from the atrium and through the back corridor.
        # Box distance can prefetch its lamps and exhibits from either entrance.
        if name == "materials":
            cells[-1].pop("portal")
    if with_strata:
        th, fy = HALLS[4][1], HALLS[4][2]
        cell = next((c for c in cells if c["id"] == "hall-strata"), None)
        if cell is None:
            lo, hi = hall_bounds(th, fy)
            cell = {"id": "hall-strata", "bounds": {"min": lo, "max": hi},
                    "portal": {"point": [round(x, 3) for x in to_world(ROOM_U0 - 0.35, fy, 0, th)],
                               "normal": [round(x, 3) for x in to_world(-1, 0, 0, th)]},
                    "minResidentSeconds": 3, "releaseDelaySeconds": 6, "models": []}
            cells.append(cell)
        cell.update(geometryScene=True, prefetchDistance=30, unloadDistance=38)   # ~1.4 M triangles: start earlier
        # The halls are stacked on one door plane: from hall 1 or 3 (below) this hall is behind its
        # portal. Keep it resident by distance there instead of releasing and publishing it again.
        cell["portal"]["releaseBehind"] = False
    # Room modules' own models (museum_rooms/<id>.py data.streamModelIds, added with ctx.model) stream
    # with their hall's cell.
    names = {v: k for k, v in HALL_IDS.items()}
    for hall in r["museum"]["halls"]:
        ids = (hall.get("data") or {}).get("streamModelIds", [])
        cell = next((c for c in cells if c["id"] == f"hall-{names.get(hall['id'], hall['id'])}"), None)
        if ids and cell is not None:
            cell["models"] += [i for i in ids if i not in cell["models"]]
    if cells:
        # Owner thread per frame: one publish, sliced uploads up to 8 MB / 2 ms (BenchStreaming.h).
        r["streaming"] = {"enabled": True, "lookaheadSeconds": 1.5, "publishPerFrame": 1,
                          "uploadBudgetMB": 8, "ownerBudgetMs": 2, "cells": cells}


TOUR_ORDER = ["Atrium", "Oculus", "DarkRoom", "Hall1-Materials", "Ramp", "Hall2-Luma", "Landing-Hall3", "Hall3-GI",
              "Hall4-Glass", "*Mirror", "Door-Hall5", "Hall5-STRATA", "Hall5-LOD", "Hall6-Range", "Hall6-VIVID-Portraits",
              "Hall6-VIVID-Closeup", "Hall6-VIVID-Walkers", "Corridor-Lights", "RoofStair", "Terrace", "Roof"]


def tour(cameras, dolly=1.4, seconds=10.0):
    """Promo tour: a slow dolly-in inside each room and a hard cut between rooms, so the camera never flies
    through a wall (shots are independent; renderbench resets temporal history on every shot change)."""
    by_name = {x["name"]: x for x in cameras}
    names = []
    for n in TOUR_ORDER:
        if n.startswith("*"):
            names += [x["name"] for x in cameras if n[1:] in x["name"] and x["name"] not in names]
        elif n in by_name:
            names.append(n)
    shots = []
    for n in names:
        c = by_name[n]
        eye, target = c["eye"], c["target"]
        d = [t - e for e, t in zip(eye, target)]
        length = max(1e-6, sum(v * v for v in d) ** 0.5)
        step = min(dolly, 0.3 * length)
        end = [e + v / length * step for e, v in zip(eye, d)]
        pose = lambda p: {"eye": [round(v, 4) for v in p], "target": target, "fovYDegrees": c["fovYDegrees"]}
        shots.append({"from": pose(eye), "to": pose(end), "duration": seconds + (4.0 if n in ("Roof", "Hall5-LOD") else 0.0)})
    return {"continuousMotion": True, "shots": shots}


if __name__ == "__main__":
    with_strata = WITH_STRATA
    import shutil
    OUT.mkdir(parents=True, exist_ok=True)
    shutil.copytree(Path(__file__).resolve().parents[2] / "demos/museum/audio", OUT / "audio", dirs_exist_ok=True)
    ta, td, lights, cameras, strata, switches, halls, extra_models, mirrors = build(with_strata)
    (OUT / "scene.json").write_text(json.dumps(recipe(ta, lights, cameras, with_strata, switches, halls, extra_models, mirrors), indent=1))
    (OUT / "tour.json").write_text(json.dumps(tour(cameras), indent=1))
    (OUT / "terra-ground.json").write_text(json.dumps(ground_snapshot()))
    print(f"museum: architecture {ta} triangles, detail {td}, lights {len(lights)}, cameras {len(cameras)}"
          + (f", STRATA {sum(strata['triangles'].values())} triangles" if strata else "") + f" -> {OUT}")
