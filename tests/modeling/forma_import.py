"""Exercise a real Forma 0.4.5 export, with optional live Forma-Pipe evaluation."""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools/models"))
import forma

CLI, MCP = sys.argv[1:3]
FIXTURE = Path(__file__).with_name("stand.glb")


def workspace(project, *calls):
    requests = [{"jsonrpc": "2.0", "id": 0, "method": "initialize", "params": {
        "protocolVersion": "2024-11-05", "capabilities": {}, "clientInfo": {"name": "forma", "version": "1"}}}]
    for i, (name, arguments) in enumerate([("open_game", {"game": str(project)}), *calls], 1):
        requests.append({"jsonrpc": "2.0", "id": i, "method": "tools/call",
                         "params": {"name": name, "arguments": arguments}})
    proc = subprocess.run([MCP, "--engine", ROOT, "--no-editor", "--port", "0"],
                          input="".join(json.dumps(r) + "\n" for r in requests),
                          text=True, capture_output=True, check=True, timeout=60)
    replies = {r["id"]: r["result"] for r in map(json.loads, proc.stdout.splitlines())}
    for i in range(1, len(requests)):
        result = replies[i]
        if result.get("isError"):
            raise RuntimeError(result)
    return [json.loads(replies[i]["content"][0]["text"]) for i in range(2, len(requests))]


class ImportTest(unittest.TestCase):
    def test_publish(self):
        doc = forma.FormaScene(FIXTURE).document()
        if os.getenv("AIVERSE_FORMA"):
            doc = forma.evaluate(ROOT / "examples/modeling/stand.forma", os.environ["AIVERSE_FORMA"])
            print("Evaluated stand.forma using the external CLI")
        with tempfile.TemporaryDirectory(prefix="forma game ") as tmp:
            project = Path(tmp)
            (project / "game.json").write_text('{"id":"stand","name":"Stand","maps":[]}')
            (project / "rules.json").write_text('{"types":{"object":{}}}')
            first = forma.publish(project, "stand", doc, CLI)
            self.assertEqual((first["revision"], first["nodes"], first["degenerateTriangles"]), (1, 2, 0))
            self.assertGreater(first["triangles"], 0)
            self.assertAlmostEqual(first["bounds"]["max"][1], 0.128)
            self.assertAlmostEqual(first["bounds"]["max"][0], 0.12)
            asset = project / "models/stand.glb"
            original = asset.read_bytes()
            self.assertEqual(original[:4], b"glTF")
            with self.assertRaisesRegex(ValueError, "overwrite"):
                forma.publish(project, "stand", doc, CLI)
            name = {"name": "stand"}
            saved, = workspace(project, ("modeling_get", name))
            self.assertEqual({n["id"]: n["material"] for n in saved["document"]["nodes"]},
                             {"base": "steel", "post": "copper"})
            steel = next(m for m in saved["document"]["materials"] if m["id"] == "steel")
            self.assertAlmostEqual(steel["metallic"], 0.8)
            self.assertAlmostEqual(steel["roughness"], 0.3)
            if os.getenv("AIVERSE_FORMA"):
                script = project / "edited stand.forma"
                script.write_text((ROOT / "examples/modeling/stand.forma").read_text().replace("240", "300"))
                doc = forma.evaluate(script, os.environ["AIVERSE_FORMA"])
                script.write_text("base = box(")
                with self.assertRaises(ValueError):
                    forma.evaluate(script, os.environ["AIVERSE_FORMA"])
                self.assertEqual(asset.read_bytes(), original)
            else:
                doc["nodes"][0]["translation"] = [0, 1, 0]
            self.assertEqual(forma.publish(project, "stand", doc, CLI, 1)["revision"], 2)
            edited = asset.read_bytes()
            self.assertNotEqual(edited, original)
            with self.assertRaisesRegex(ValueError, "revision conflict"):
                forma.publish(project, "stand", doc, CLI, 1)
            self.assertEqual(asset.read_bytes(), edited)
            undo, export = workspace(project, ("modeling_undo", dict(name, expectedRevision=2)),
                                     ("modeling_export", dict(name, expectedRevision=3)))
            self.assertEqual(undo["document"], saved["document"])
            self.assertEqual(asset.read_bytes(), original)
            print(f"PASS {export['triangles']} triangles, metre scale, PBR, revision checks, MCP reopen and undo")

    def test_bad_input(self):
        with tempfile.TemporaryDirectory() as tmp:
            broken = Path(tmp) / "broken.glb"
            broken.write_bytes(FIXTURE.read_bytes()[:-1])
            with self.assertRaisesRegex(ValueError, "header"):
                forma.FormaScene(broken)
            with self.assertRaisesRegex(ValueError, "missing"):
                forma.evaluate(broken, str(Path(tmp) / "missing"))
            with self.assertRaisesRegex(ValueError, "invalid model name"):
                forma.publish(Path(tmp), "../outside", {}, CLI)


if __name__ == "__main__":
    unittest.main(argv=sys.argv[:1])
