#!/usr/bin/env python3
"""Starter geometry for the web walk-through example: one room (floor, four walls, half a ceiling as an
opening for the sun) and a pillar, written as room.gltf + room.bin next to this script. Walls are
two-sided quads; replace this with your own glTF (Blender export, tools/modeling, building-gen) when ready."""
import json
import struct
from pathlib import Path

W, H, D = 4.0, 3.0, 4.0
quads = [
    ((-W, 0, -D), (W, 0, -D), (W, 0, D), (-W, 0, D)),          # floor
    ((-W, 0, -D), (-W, H, -D), (W, H, -D), (W, 0, -D)),        # back wall
    ((-W, 0, D), (W, 0, D), (W, H, D), (-W, H, D)),            # front wall
    ((-W, 0, -D), (-W, 0, D), (-W, H, D), (-W, H, -D)),        # left wall
    ((W, 0, -D), (W, H, -D), (W, H, D), (W, 0, D)),            # right wall
    ((-W, H, -D), (-W, H, 0), (W, H, 0), (W, H, -D)),          # half ceiling
    ((0, 0, 0), (0.5, 0, 0), (0.5, 2, 0), (0, 2, 0)),          # pillar
    ((0.5, 0, 0), (0.5, 0, 0.5), (0.5, 2, 0.5), (0.5, 2, 0)),
    ((0.5, 0, 0.5), (0, 0, 0.5), (0, 2, 0.5), (0.5, 2, 0.5)),
    ((0, 0, 0.5), (0, 0, 0), (0, 2, 0), (0, 2, 0.5)),
]


def sub(a, b): return [a[i] - b[i] for i in range(3)]
def cross(a, b): return [a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]]


pos, nor, idx = [], [], []
for quad in quads:
    for wind in (quad, quad[::-1]):                            # both sides
        n = cross(sub(wind[1], wind[0]), sub(wind[2], wind[0]))
        length = sum(x * x for x in n) ** 0.5
        n = [x / length for x in n]
        base = len(pos)
        for p in wind:
            pos.append(p); nor.append(n)
        idx += [base, base + 1, base + 2, base, base + 2, base + 3]
pb = b"".join(struct.pack("<3f", *p) for p in pos)
nb = b"".join(struct.pack("<3f", *n) for n in nor)
ib = b"".join(struct.pack("<H", i) for i in idx)
out = Path(__file__).resolve().parent
(out / "room.bin").write_bytes(pb + nb + ib)
gltf = {
    "asset": {"version": "2.0"}, "scene": 0, "scenes": [{"nodes": [0]}], "nodes": [{"mesh": 0}],
    "meshes": [{"primitives": [{"attributes": {"POSITION": 0, "NORMAL": 1}, "indices": 2, "material": 0}]}],
    "materials": [{"pbrMetallicRoughness": {"baseColorFactor": [0.75, 0.7, 0.65, 1], "metallicFactor": 0, "roughnessFactor": 0.8}}],
    "buffers": [{"uri": "room.bin", "byteLength": len(pb) + len(nb) + len(ib)}],
    "bufferViews": [{"buffer": 0, "byteOffset": 0, "byteLength": len(pb), "target": 34962},
                    {"buffer": 0, "byteOffset": len(pb), "byteLength": len(nb), "target": 34962},
                    {"buffer": 0, "byteOffset": len(pb) + len(nb), "byteLength": len(ib), "target": 34963}],
    "accessors": [{"bufferView": 0, "componentType": 5126, "count": len(pos), "type": "VEC3",
                   "min": [min(p[i] for p in pos) for i in range(3)], "max": [max(p[i] for p in pos) for i in range(3)]},
                  {"bufferView": 1, "componentType": 5126, "count": len(nor), "type": "VEC3"},
                  {"bufferView": 2, "componentType": 5123, "count": len(idx), "type": "SCALAR"}],
}
(out / "room.gltf").write_text(json.dumps(gltf))
print(f"wrote room.gltf ({len(idx) // 3} triangles)")
