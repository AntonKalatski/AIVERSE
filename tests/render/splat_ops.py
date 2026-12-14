#!/usr/bin/env python3
"""Splat scan operations end to end through the native MCP server (headless Workspace, docs/splats.md stage G5):
splat_list, splat_info, splat_convert to .aspl, splat_proxy (OBJ), splat_light, splat_preview (base64 PNG and file), splat_place (new object and an
existing one, other components kept), the saved map carrying components.SplatScene, and refusals.

Usage: splat_ops.py <aiversemcp>"""
import base64
import json
import shutil
import struct
import sys
import tempfile
from pathlib import Path

root = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root / "tools" / "mcp"))
import workspace_stdio  # noqa: E402

mcp = sys.argv[1]
fails = []


def check(ok, why):
    if not ok:
        fails.append(why)


def png_size(data):
    check(data[:8] == b"\x89PNG\r\n\x1a\n", "PNG signature")
    return struct.unpack(">II", data[16:24])


with tempfile.TemporaryDirectory() as tmp:
    project = Path(tmp) / "game"
    shutil.copytree(root / "demos" / "splat-scene", project)
    # a mesh .ply must not be listed as a scan
    (project / "models").mkdir()
    (project / "models" / "mesh.ply").write_text("ply\nformat ascii 1.0\nelement vertex 1\nproperty float x\n"
                                                 "property float y\nproperty float z\nend_header\n0 0 0\n")
    edits = [
        ("splat_list", {}),
        ("splat_info", {"path": "scans/garden.aspl"}),
        ("splat_convert", {"path": "scans/garden.aspl", "out": "scans/copy.aspl", "compress": False}),
        ("splat_info", {"path": "scans/copy.aspl"}),
        ("splat_preview", {"path": "scans/garden.aspl", "width": 160, "height": 96, "yaw": 30, "pitch": 30}),
        ("splat_preview", {"path": "scans/garden.aspl", "width": 64, "height": 48, "out": "previews/garden.png"}),
        ("splat_place", {"path": "scans/copy.aspl", "type": "scan", "x": 4.5, "z": 4.5, "rotation": [45, 0, 0], "scale": 0.5}),
        ("entity_update", {"index": 1, "set": {"components": {"Other": {"a": 1}}}}),
        ("splat_place", {"path": "scans/garden.aspl", "index": 1, "lodBias": 0}),
        ("splat_info", {"path": "../outside.aspl"}),
        ("splat_convert", {"path": "scans/garden.aspl", "out": "scans/x.ply"}),
        ("splat_info", {"path": "models/mesh.ply"}),
        ("splat_place", {"path": "scans/missing.aspl", "type": "scan", "x": 1, "z": 1}),
        ("splat_place", {"path": "scans/garden.aspl", "type": "scan", "x": 1, "z": 1, "scale": 0}),
        ("map_save", {}),
        ("splat_proxy", {"path": "scans/garden.aspl", "cell": 0.25, "out": "scans/garden_proxy.obj"}),
        ("splat_proxy", {"path": "scans/garden.aspl", "out": "scans/garden_proxy.txt"}),
        ("splat_light", {"path": "scans/garden.aspl", "at": [2.5, 1.0, 0.0]}),
    ]
    out = workspace_stdio.run(mcp, project, edits)
    (listed, info, conv, info2, preview, prevfile, placed, _upd, placed2,
     outside, badext, mesh, missing, badscale, saved, proxy, badproxy, light) = out
    paths = sorted((s["path"], s["format"]) for s in listed.get("scans", []))
    check(paths == [("scans/garden.aspl", "aspl")], f"list {paths}")
    check(info.get("format") == "aspl" and info.get("splats") == 40000 and info.get("chunks") == 157 and
          info.get("sh_degree") == 0, f"info {info}")
    b = info.get("bounds", {})
    check(b and abs(b["min"][0] + 4.0) < 0.1 and abs(b["max"][1] - 3.3) < 0.2, f"bounds {b}")
    check(conv.get("splats") == 40000 and conv.get("compressed") is False and conv.get("bytes_out", 0) > conv.get("bytes_in", 1),
          f"convert {conv}")
    check(info2.get("splats") == 40000 and info2.get("chunks") == 157, f"converted info {info2}")
    check(preview.get("width") == 160 and preview.get("visible", 0) > 30000, f"preview {dict((k, v) for k, v in preview.items() if k != 'png_base64')}")
    check(png_size(base64.b64decode(preview.get("png_base64", ""))) == (160, 96), "preview PNG size")
    f = project / "previews" / "garden.png"
    check(f.exists() and png_size(f.read_bytes()) == (64, 48), "preview file")
    ent = placed.get("entity", {})
    check(ent.get("type") == "scan" and ent.get("index") == 2, f"placed {placed}")
    check("failure" not in placed2, f"place on existing {placed2}")
    check("failure" in outside, "path outside the game refused")
    check("failure" in badext, "non-.aspl output refused")
    check("failure" in mesh, "mesh .ply is not a scan")
    check("failure" in missing, "missing scan refused")
    check("failure" in badscale, "scale 0 refused")
    check("failure" not in saved, f"map_save {saved}")
    # garden: ground disc radius 4 m (about 32x32 cells of 0.25 m), tree crown top near 3.3 m
    check(proxy.get("grid") in ([32, 32], [33, 33]) and proxy.get("filled", 0) > 600 and
          2.5 < proxy.get("max_height", 0) < 3.6 and proxy.get("triangles", 0) > 1000, f"proxy {proxy}")
    obj = project / "scans" / "garden_proxy.obj"
    lines = obj.read_text().splitlines() if obj.exists() else []
    check(sum(l.startswith("f ") for l in lines) == proxy.get("triangles"), "proxy OBJ faces")
    check("failure" in badproxy, "non-OBJ proxy output refused")
    # a point above green moss: green-dominant light, more from below (ground) than from above
    co, dn, up = light.get("coeffs", []), light.get("irradiance_down", [0, 0, 0]), light.get("irradiance_up", [0, 0, 0])
    check(len(co) == 12 and co[1] > co[0] and co[1] > co[2] and dn[1] > up[1], f"light {light}")
    m = json.loads((project / "maps" / "garden.json").read_text())
    ents = m["entities"]
    check(len(ents) == 3, f"entities {len(ents)}")
    if len(ents) == 3:
        s2 = ents[2].get("components", {}).get("SplatScene", {})
        check(s2.get("path") == "scans/copy.aspl" and s2.get("rotation") == [45, 0, 0] and s2.get("scale") == 0.5, f"new {s2}")
        c1 = ents[1].get("components", {})
        check(c1.get("Other") == {"a": 1} and c1.get("SplatScene", {}).get("lodBias") == 0 and
              c1.get("SplatScene", {}).get("path") == "scans/garden.aspl", f"existing {c1}")

if fails:
    for f in fails:
        print("FAIL", f)
    sys.exit(1)
print("splat ops: PASS")
