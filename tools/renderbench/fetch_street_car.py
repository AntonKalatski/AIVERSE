#!/usr/bin/env python3
"""Fetch the car for the SHATTER street scene and strip its logos.

Source: Khronos glTF Sample Assets, "Car Concept" (CC-BY 4.0; logos and trademarks are excluded from that licence, so
this script replaces every texture that carries one with a neutral image). Credit: Khronos Group glTF Sample Assets,
Models/CarConcept, https://github.com/KhronosGroup/glTF-Sample-Assets (CC-BY 4.0).

Usage: python3 fetch_street_car.py <output-folder>   -> writes car.glb and prints its world bounds.
"""
import io
import json
import struct
import sys
import urllib.request
from pathlib import Path

import numpy as np
from PIL import Image

URL = "https://raw.githubusercontent.com/KhronosGroup/glTF-Sample-Assets/main/Models/CarConcept/glTF-Binary/CarConcept.glb"
OUT = Path(sys.argv[1] if len(sys.argv) > 1 else ".")


def png(img):
    b = io.BytesIO()
    img.save(b, "PNG")
    return b.getvalue()


def main():
    OUT.mkdir(parents=True, exist_ok=True)
    raw = urllib.request.urlopen(URL, timeout=120).read()
    jlen = struct.unpack("<I", raw[12:16])[0]
    j = json.loads(raw[20:20 + jlen])
    bin_off = 20 + jlen + 8
    blob = raw[bin_off:]
    images = []
    for im in j["images"]:
        bv = j["bufferViews"][im["bufferView"]]
        data = blob[bv.get("byteOffset", 0):bv.get("byteOffset", 0) + bv["byteLength"]]
        images.append(Image.open(io.BytesIO(data)))
    # Images that carry the Khronos logo or lettering (found by inspection): the logo plate (3), the tyre sidewall
    # colour with lettering (10) and its embossed normal map (11).
    blank = {3: Image.new("RGB", images[3].size, (0, 0, 0)),
             10: Image.new("RGB", images[10].size, (24, 24, 24)),
             11: Image.new("RGB", images[11].size, (128, 128, 255))}
    for i, img in blank.items():
        images[i] = img
    for m in j["materials"]:
        # The engine reads one UV set: the baked occlusion on TEXCOORD_1 would land on the wrong UVs.
        m.pop("occlusionTexture", None)
        name = m.get("name") or ""
        if name.startswith("Paint"):  # metallic flake normal needs its texture transform; keep a clean clear coat
            m.pop("normalTexture", None)
            m["pbrMetallicRoughness"]["metallicFactor"] = 0.35
            m["pbrMetallicRoughness"]["roughnessFactor"] = 0.18
        if name == "Glass":  # no refraction in the engine: tinted glass with alpha
            m.pop("extensions", None)
            m["pbrMetallicRoughness"] = {"baseColorFactor": [0.02, 0.025, 0.03, 0.55], "metallicFactor": 0, "roughnessFactor": 0.02}
            m["alphaMode"] = "BLEND"
        if name == "License":  # plain white plate instead of the logo
            m["pbrMetallicRoughness"] = {"baseColorFactor": [0.85, 0.85, 0.82, 1], "metallicFactor": 0.1, "roughnessFactor": 0.45}
    # Drop the steering wheel emblem node's mesh.
    for n in j["nodes"]:
        if n.get("name") == "InteriorSteeringEmblem":
            n.pop("mesh", None)
    # Rebuild the binary buffer: keep every bufferView, re-encode images.
    new = bytearray()
    image_views = {im["bufferView"]: k for k, im in enumerate(j["images"])}
    for vi, bv in enumerate(j["bufferViews"]):
        while len(new) % 4:
            new.append(0)
        if vi in image_views:
            data = png(images[image_views[vi]].convert("RGB") if image_views[vi] in blank else images[image_views[vi]])
        else:
            data = blob[bv.get("byteOffset", 0):bv.get("byteOffset", 0) + bv["byteLength"]]
        bv["byteOffset"] = len(new)
        bv["byteLength"] = len(data)
        new.extend(data)
    while len(new) % 4:
        new.append(0)
    j["buffers"] = [{"byteLength": len(new)}]
    j.setdefault("asset", {})["copyright"] = "Khronos Group glTF Sample Assets, Car Concept, CC-BY 4.0 (logos removed)"
    js = json.dumps(j).encode()
    while len(js) % 4:
        js += b" "
    out = struct.pack("<III", 0x46546C67, 2, 12 + 8 + len(js) + 8 + len(new))
    out += struct.pack("<II", len(js), 0x4E4F534A) + js + struct.pack("<II", len(new), 0x004E4942) + bytes(new)
    (OUT / "car.glb").write_bytes(out)
    # World bounds through the node hierarchy.
    def mat(n):
        if "matrix" in n:
            return np.array(n["matrix"], float).reshape(4, 4).T
        t = np.eye(4)
        if "translation" in n:
            t[:3, 3] = n["translation"]
        r = np.eye(4)
        if "rotation" in n:
            x, y, z, w = n["rotation"]
            r[:3, :3] = [[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
                         [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
                         [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]]
        s = np.eye(4)
        if "scale" in n:
            s[0, 0], s[1, 1], s[2, 2] = n["scale"]
        return t @ r @ s
    lo, hi = np.full(3, 1e9), np.full(3, -1e9)
    def walk(i, parent):
        n = j["nodes"][i]
        m = parent @ mat(n)
        if "mesh" in n:
            for p in j["meshes"][n["mesh"]]["primitives"]:
                a = j["accessors"][p["attributes"]["POSITION"]]
                for c in np.array(np.meshgrid(*zip(a["min"], a["max"]))).T.reshape(-1, 3):
                    w = (m @ np.append(c, 1))[:3]
                    lo[:] = np.minimum(lo, w); hi[:] = np.maximum(hi, w)
        for c in n.get("children", []):
            walk(c, m)
    for r in j["scenes"][j.get("scene", 0)]["nodes"]:
        walk(r, np.eye(4))
    print(json.dumps({"car": str(OUT / "car.glb"), "min": lo.round(3).tolist(), "max": hi.round(3).tolist()}))


if __name__ == "__main__":
    main()
