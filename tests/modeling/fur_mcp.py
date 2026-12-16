"""Reopen a real FUR document across MCP processes and verify exported LOD budgets."""
import json
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


def workspace(project, *calls):
    requests = [{"jsonrpc": "2.0", "id": 0, "method": "initialize", "params": {
        "protocolVersion": "2024-11-05", "capabilities": {}, "clientInfo": {"name": "fur", "version": "1"}}}]
    for i, (name, args) in enumerate([("open_game", {"game": str(project)}), *calls], 1):
        requests.append({"jsonrpc": "2.0", "id": i, "method": "tools/call",
                         "params": {"name": name, "arguments": args}})
    proc = subprocess.run([sys.argv[1], "--engine", ROOT, "--no-editor", "--port", "0"],
                          input="".join(json.dumps(r) + "\n" for r in requests),
                          text=True, capture_output=True, check=True, timeout=90)
    replies = {r["id"]: r["result"] for r in map(json.loads, proc.stdout.splitlines())}
    if replies[1].get("isError"):
        raise RuntimeError("open_game failed")
    return [None if replies[i].get("isError") else json.loads(replies[i]["content"][0]["text"])
            for i in range(2, len(requests))]


class FurTest(unittest.TestCase):
    def test_round_trip(self):
        with tempfile.TemporaryDirectory(prefix="fur-") as tmp:
            project = Path(tmp)
            (project / "game.json").write_text('{"id":"coat","name":"Coat","maps":[]}')
            (project / "rules.json").write_text('{"types":{"object":{}}}')
            name = {"name": "coat"}
            node = {"id": "patch", "geometry": {"kind": "box"}}
            document = {"version": 1, "nodes": [node]}
            rev = lambda n: dict(name, expectedRevision=n)
            coat = dict(node, fur={"size": 64, "tufts": 64, "flow": "-u", "repeat": 2, "style": "wavy", "along": 3, "taper": 0.6, "softness": 0.85, "clump": 0.8, "guard": 0.65, "lockWidth": 0.006, "splitTips": True, "shadowDiffusion": 0.003, "occlusion": 0.87, "exposure": 1.25})
            put = lambda n, value: dict(rev(n), commands=[dict(op="put", collection="nodes", id="patch", value=value)])
            catalog, initial, edit, stale, invalid, undo, redo = workspace(
                project, ("modeling_catalog", {}), ("modeling_create", dict(name, document=document)),
                ("modeling_edit", put(1, coat)), ("modeling_edit", put(1, node)),
                ("modeling_edit", put(2, dict(node, fur={"tufts": 2049}))),
                ("modeling_undo", rev(2)), ("modeling_redo", rev(3)))
            self.assertEqual(catalog["fur"]["tufts"], [0, 2048])
            self.assertEqual(catalog["fur"]["softness"], [0, 1])
            self.assertEqual(catalog["fur"]["clump"], [0, 1])
            self.assertEqual(catalog["fur"]["occlusion"], [0, 1])
            self.assertEqual(catalog["fur"]["shadowDiffusion"], [0, 1])
            self.assertEqual(catalog["fur"]["lockWidth"], [0, 1])
            self.assertEqual(catalog["fur"]["splitTips"], [False, True])
            self.assertEqual(catalog["fur"]["guard"], [0, 1])
            self.assertEqual(catalog["fur"]["exposure"], [-2, 2])
            self.assertEqual((initial["revision"], edit["revision"]), (1, 2))
            self.assertIsNone(stale)
            self.assertIsNone(invalid)
            self.assertNotIn("fur", undo["document"]["nodes"][0])
            self.assertEqual(redo["revision"], 4)
            read, built, exported = workspace(project, ("modeling_get", name), ("modeling_build", rev(4)),
                                              ("modeling_export", rev(4)))
            self.assertEqual(read["document"]["nodes"][0], coat)
            self.assertEqual(built["fur"][0]["extraTriangles"], 288)
            data = (project / exported["path"]).read_bytes()
            self.assertEqual(data[:4], b"glTF")
            asset = json.loads(data[20:20+struct.unpack_from("<I", data, 12)[0]])
            self.assertEqual(len(asset["images"]), 2)
            for mesh in asset["meshes"]:
                material = asset["materials"][mesh["primitives"][0]["material"]]
                self.assertAlmostEqual(material["extras"]["aiverseShadowDiffusion"], 0.003)
            self.assertEqual([asset["accessors"][mesh["primitives"][0]["indices"]]["count"] // 3
                              for mesh in asset["meshes"]], [300, 60, 12])


if __name__ == "__main__":
    unittest.main(argv=[sys.argv[0]])
