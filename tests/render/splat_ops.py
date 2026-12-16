#!/usr/bin/env python3
"""Splat scan operations end to end through the native MCP server (headless Workspace, docs/splats.md stage G5):
splat_list, splat_info, splat_convert to .aspl, splat_proxy (OBJ and static scene), splat_light, splat_preview (base64 PNG and file), splat_place (new object and an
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
    # Exercise an actual mobile entity. GameCore reads motion from move.speed.
    rules_path = project / "rules.json"
    rules = json.loads(rules_path.read_text())
    rules["types"]["soldier"]["move"] = {"speed": 2}
    rules_path.write_text(json.dumps(rules))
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
        ("splat_proxy", {"path": "scans/garden.aspl", "out": "scans/garden.proxy.json"}),
        ("splat_proxy", {"path": "scans/garden.aspl", "cell": 1, "out": "scans/garden.proxy.json"}),
        ("splat_proxy", {"path": "scans/garden.aspl", "out": "game.json"}),
    ]
    out = workspace_stdio.run(mcp, project, edits)
    (listed, info, conv, info2, preview, prevfile, placed, _upd, placed2,
     outside, badext, mesh, missing, badscale, saved, proxy, badproxy, light, baked, duplicate, reserved) = out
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
    check("failure" in badproxy and "failure" in reserved, "unrelated proxy output refused")
    check("failure" in duplicate, "existing bake preserved")
    check(baked.get("out") == "scans/garden.proxy.json", "static scene path")
    [body] = json.loads((project / "scans" / "garden.proxy.json").read_text())["bodies"]
    check(body["motion"] == "static" and body["shape"] == "mesh" and body["id"] == "scan", "static scene body")
    check(len(body["indices"]) == proxy.get("triangles") * 3 and
          max(body["indices"]) < len(body["vertices"]) <= 65536, "collision mesh matches OBJ")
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

    # The original garden is a static 1x1 structure snapped to (10.5, 7.5).
    # Its facing rotates local -Z to +X. The moving soldier at index 1 must not be offered.
    [fresh] = workspace_stdio.run(mcp, project, [("splat_info", {"path": "scans/garden.aspl"})])
    [placement] = fresh["placements"]
    check(placement["index"] == 0 and placement["type"] == "scan", "static placements only")
    args = {"path": "scans/garden.aspl", "placement": placement["token"], "out": "scans/map.proxy.json"}
    world, wrong, unknown, nofile, obj, moved, stale = workspace_stdio.run(mcp, project, [
        ("splat_proxy", args),
        ("splat_proxy", {**args, "path": "scans/copy.aspl", "out": "wrong.proxy.json"}),
        ("splat_proxy", {**args, "placement": "missing", "out": "bad.proxy.json"}),
        ("splat_proxy", {"path": args["path"], "placement": placement["token"]}),
        ("splat_proxy", {**args, "out": "bad.obj"}),
        ("splat_place", {"path": args["path"], "index": 0, "offset": [1, 2, 3]}),
        ("splat_proxy", {**args, "out": "old.proxy.json"})])
    check(world.get("space") == "world" and world.get("index") == 0, f"map proxy {world}")
    if not (project / args["out"]).is_file():
        raise AssertionError(f"placed proxy was not written: {world}")
    [placed_body] = json.loads((project / args["out"]).read_text())["bodies"]
    check(placed_body["id"] == "scan-0" and placed_body["indices"] == body["indices"], "placed mesh topology")
    check(len(placed_body["vertices"]) == len(body["vertices"]) and all(
        abs(u - (10.5 - z)) < 1e-4 and abs(v - y) < 1e-4 and abs(w - (7.5 + x)) < 1e-4
        for (x, y, z), (u, v, w) in zip(body["vertices"], placed_body["vertices"])), "all vertices follow client placement")
    check("failure" not in moved and all("failure" in r for r in [wrong, unknown, nofile, obj, stale]), "invalid placement and stale tokens refused")
    check(not any((project / f).exists() for f in ["wrong.proxy.json", "bad.proxy.json", "bad.obj", "old.proxy.json"]), "no output on refusal")

    edit = {"path": "scans/garden.aspl", "out": "scans/cropped.aspl", "crop": [-1, -3, -1, 1, 4, 1],
            "scale": 2, "minOpacity": 0.1, "alignGround": True}
    cropped, bounds, duplicate, backwards, empty, negative, malformed = workspace_stdio.run(mcp, project, [
        ("splat_convert", edit), ("splat_info", {"path": edit["out"]}), ("splat_convert", edit),
        ("splat_convert", {**edit, "out": "bad.aspl", "crop": [1, 0, 0, -1, 0, 0]}),
        ("splat_convert", {**edit, "out": "bad.aspl", "crop": [50, 50, 50, 90, 90, 90]}),
        ("splat_convert", {**edit, "out": "bad.aspl", "scale": -2}),
        ("splat_convert", {**edit, "out": "bad.aspl", "crop": [0, 1, 2]})])
    check(0 < cropped.get("filtered", 0) < 40000 and cropped.get("splats") == bounds.get("splats"), "filtered count")
    bb = bounds.get("bounds", {})
    check(bb and abs(bb["min"][1]) < 0.001 and all(abs(bb["min"][k] + bb["max"][k]) < 0.001
          and bb["max"][k] <= 2.001 for k in (0, 2)), "centred crop with grounded base")
    check(all("failure" in r for r in [duplicate, backwards, empty, negative, malformed]) and
          not (project / "bad.aspl").exists(), "invalid edits and existing output refused")

    probe = {"path": "scans/garden.aspl", "at": [2.5, 1, 0], "bakeFolder": "maps/garden.bake"}
    initial, mismatch, invalid, published, again, status = workspace_stdio.run(mcp, project, [
        ("lightbake_get", {}), ("splat_light", {**probe, "bakeFolder": "maps/other.bake"}),
        ("splat_light", {**probe, "at": [0, "x", 0]}), ("splat_light", probe),
        ("splat_light", {**probe, "at": [3, 0, 0]}), ("lightbake_get", {})])
    check(not initial["bake"]["exists"] and initial["bake"]["folder"] == probe["bakeFolder"], "unbaked garden")
    check("failure" in mismatch and "failure" in again and "failure" in invalid, "probe export guards")
    check(published.get("bakeFolder") == probe["bakeFolder"] and status["bake"]["exists"] and
          status["bake"]["mode"] == "indirect" and status["bake"]["stats"]["probes"] == 1, "lightbake index")
    folder = project / probe["bakeFolder"]
    check(not (project / "maps/other.bake").exists() and sorted(p.name for p in folder.iterdir()) ==
          ["lightmap.json", "probes.bin"], "probe-only map bake")
    packed = struct.unpack("<12e", (folder / "probes.bin").read_bytes())
    check(max(abs(a - b) for a, b in zip(co, packed)) < 0.001, "half precision coefficients preserved")

    # A glTF sidecar scan and ordinary mesh share a folder. The first extension appears after
    # a >4K metadata block to exercise the scan list's bounded-memory probe.
    scan = project / "scans"
    (scan / "mesh.gltf").write_text('{"asset":{"version":"2.0"},"meshes":[]}')
    binary = struct.pack("<14f", 1, 2, 3, 0, 0, 0, 1, .2, .3, .4, .9, .1, .2, .3)
    (scan / "room data.bin").write_bytes(binary)
    ext = "KHR_gaussian_splatting"
    attrs = {"POSITION": 0, ext+":ROTATION": 1, ext+":SCALE": 2, ext+":OPACITY": 3, ext+":SH_DEGREE_0_COEF_0": 4}
    source = {"asset": {"version": "2.0", "generator": "a" * 5100}, "extensionsUsed": [ext],
              "buffers": [{"uri": "room%20data.bin", "byteLength": len(binary)}],
              "bufferViews": [{"buffer": 0, "byteLength": len(binary), "byteStride": len(binary)}],
              "accessors": [{"type": shape, "componentType": 5126, "count": 1, "bufferView": 0, "byteOffset": off}
                            for shape, off in zip(["VEC3", "VEC4", "VEC3", "SCALAR", "VEC3"], [0, 12, 28, 40, 44])],
              "meshes": [{"primitives": [{"mode": 0, "attributes": attrs, "extensions":
                          {ext: {"kernel": "ellipse", "colorSpace": "lin_rec709_display"}}}]}]}
    (scan / "room.gltf").write_text(json.dumps(source))
    args = {"path": "scans/room.gltf"}
    listed, scan_info, converted, stored = workspace_stdio.run(mcp, project, [
        ("splat_list", {}), ("splat_info", args), ("splat_convert", {**args, "out": "scans/room.aspl"}),
        ("splat_info", {"path": "scans/room.aspl"})])
    gltfs = [s["path"] for s in listed.get("scans", []) if s["format"] == "gltf"]
    check(gltfs == ["scans/room.gltf"], f"glTF discovery {gltfs}")
    check(scan_info.get("bounds", {}).get("min") == [1, 2, 3], f"glTF sidecar {scan_info}")
    check(converted.get("splats") == stored.get("splats") == 1, f"glTF conversion {converted} {stored}")

if fails:
    for f in fails:
        print("FAIL", f)
    sys.exit(1)
print("splat ops: PASS")
