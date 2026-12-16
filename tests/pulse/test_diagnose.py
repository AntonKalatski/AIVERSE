"""Localized PULSE diagnosis, measured contrasts and document identity checks."""
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

TOOL = Path(__file__).resolve().parents[2] / "tools/pulse/diagnose.py"
sys.path.insert(0, str(TOOL.parent))
import diagnose
import resolve


class Diagnosis(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory(dir=Path.cwd())
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.capture = self.root / "flight.jsonl"
        self.project = self.root / "game"
        self.engine = self.root / "checkout"
        (self.project / "maps").mkdir(parents=True)
        (self.project / "scripts").mkdir()
        (self.engine / "engine").mkdir(parents=True)
        (self.engine / "engine/systems.cpp").write_text('sim.addSystem("economy", run);')
        (self.project / "scripts/foo.lua").write_text("error('must not run')\nfunction f() end")
        (self.project / "rules.json").write_text('{"types":{"hidden":{}}}')
        self.maps = self.project / "maps/area.json"
        self.maps.write_text('{"title":"hidden"}')
        self.game = self.project / "game.json"
        self.game.write_text('{"maps":[{"file":"maps/area.json"}]}')
        self.lua = "lua.sim.08e9b1bea05be5b8.L2"
        self.rows = []
        for i in range(1, 5):
            slow = i == 4
            self.rows.append({
                "f": i, "serial": i, "ms": 48 if slow else 12, "body": 27 if slow else 9,
                "s": {"sim": 18 if slow else 5, "ecs.economy": 17 if slow else 4,
                      "platform.threadCpu": 22 if slow else 8, "platform.drawable": 12 if slow else 2,
                      self.lua: 10 if slow else 1},
                "ctx": {"projectIdentity": resolve._id(self.game.read_bytes()),
                        "mapIdentity": resolve._id(self.maps.read_bytes()), "region": "map.0",
                        "eye": [6 if i != 3 else 400, 5, -2], "yaw": 0.1, "tick": i + 99,
                        "events": ["rain"] if slow else [],
                        "resources": [{"kind": "type_load", "id": "type.0", "ms": 3}]}})
        self.rows[-1]["s"]["resource.type.0"] = 3
        self.rows[-1]["ctx"]["pacing"] = {"endFrameMs": 16, "nextFrameMs": 5}
        self.rows.extend([{"gpu": 4, "ms": 20, "p": {"scene": 14}},
                          {"gpu": 2, "ms": 5, "p": {"scene": 3}},
                          {"f": 5, "ms": 800, "startup": True}])

    def write(self):
        self.capture.write_text("".join(json.dumps(row) + "\n" for row in self.rows))

    def result(self, **args):
        self.write()
        return diagnose.diagnose(self.capture, self.project, engine=self.engine, **args)

    def test_worst_frame_and_nested_observations(self):
        data = self.result()
        self.assertEqual(data["captureSha256"], hashlib.sha256(self.capture.read_bytes()).hexdigest())
        self.assertEqual((data["frame"], data["tick"]), (4, 103))
        self.assertEqual(data["location"]["cell"], [0, 0, -1])
        self.assertEqual(data["events"], ["rain"])
        self.assertEqual(data["identity"]["status"], "matched")
        self.assertEqual(data["inBudgetPeers"], 2)
        self.assertEqual(data["waits"]["threadOffCpuMs"], 26)
        self.assertEqual(data["waits"]["outsideBodyContrast"]["deltaMs"], 18)
        self.assertEqual(data["waits"]["pacing"]["nextFrameMs"], 5)
        self.assertEqual(data["timings"]["gpuMs"], 20)
        self.assertEqual(data["sourceHints"]["resource.type.0"][0]["index"], 0)
        self.assertEqual(data["sourceHints"]["ecs.economy"][0]["root"], "engine")
        self.assertEqual(data["sourceHints"][self.lua][0]["path"], "scripts/foo.lua")
        self.assertEqual([(r["label"], r["deltaMs"]) for r in data["sourceIncreases"]],
                         [("ecs.economy", 13), (self.lua, 9)])
        self.assertIn("resource.type.0", data["sourceMs"])  # no peer sample, never impute zero
        self.assertNotIn("hidden", json.dumps(data))

    def test_template_comments_preserve_document_identity_and_lines(self):
        self.game.write_text('// template header\n{"url":"https://example.org",/* maps */"maps":["maps/area.json"]}')
        self.assertEqual(self.result()["identity"]["status"], "project_mismatch")
        for row in self.rows[:4]:
            row["ctx"]["projectIdentity"] = resolve._id(self.game.read_bytes())
        (self.project / "rules.json").write_text('// rules header\n{"types":{\n"hidden":{}}}')
        data = self.result()
        self.assertEqual(data["identity"]["status"], "matched")
        self.assertEqual(data["sourceHints"]["resource.type.0"][0]["line"], 3)

    def test_explicit_frame_missing_measurements_or_peers(self):
        self.rows[0]["s"].pop("platform.threadCpu")
        result = self.result(frame=1)
        self.assertIsNone(result["timings"]["gpuMs"])
        self.assertIsNone(result["waits"]["threadOffCpuMs"])
        self.assertEqual(result["sourceIncreases"], [])
        self.assertEqual(result["sourceHints"]["type.0"][0]["index"], 0)
        data = self.result(fps=100)
        self.assertEqual(data["inBudgetPeers"], 0)
        self.assertEqual(data["stageIncreases"], [])
        self.assertEqual(data["sourceIncreases"], [])
        for options in ({"frame": 5}, {"fps": 0}, {"frame": 7}):
            with self.assertRaises(ValueError):
                self.result(**options)

    def test_no_lookup_for_mismatch_missing_or_mixed_identity(self):
        with patch.object(resolve, "resolve", side_effect=AssertionError):
            original = self.game.read_bytes()
            self.game.write_bytes(original + b" ")
            self.assertEqual(self.result()["identity"]["status"], "project_mismatch")
            self.game.write_bytes(original)
            self.maps.write_text("{}")
            self.assertEqual(self.result()["identity"]["status"], "map_mismatch")
            self.rows[1]["ctx"]["mapIdentity"] = "0" * 16
            data = self.result()
            self.assertEqual(data["identity"]["status"], "unverified")
            self.assertEqual(data["inBudgetPeers"], 1)
            for row in self.rows[:4]:
                row["ctx"].pop("mapIdentity")
            self.assertEqual(self.result()["sourceHints"], {})

    def test_reject_unsafe_map_and_capture(self):
        self.game.write_text('{"maps":["maps/../rules.json"]}')
        for row in self.rows[:4]:
            row["ctx"]["projectIdentity"] = resolve._id(self.game.read_bytes())
            row["ctx"]["mapIdentity"] = resolve._id((self.project / "rules.json").read_bytes())
        self.assertEqual(self.result()["identity"]["status"], "unverified")
        self.capture.write_text("\n" * 32769)
        with self.assertRaises(ValueError):
            diagnose.diagnose(self.capture, self.project)
        self.write()
        link = self.root / "link"
        try:
            link.symlink_to(self.capture)
        except OSError:
            self.skipTest("symlinks unavailable")
        with self.assertRaises(ValueError):
            diagnose.diagnose(link, self.project)

    def test_cli_no_paths_or_opaque_payloads(self):
        self.rows[3]["s"]["relative/hidden"] = 20
        self.rows[3]["ctx"]["events"].append("relative/hidden")
        self.rows[3]["ctx"]["private"] = str(self.root)
        self.write()
        def run(*extra):
            return subprocess.run([sys.executable, "-I", "-B", str(TOOL), "--capture", str(self.capture),
                                   "--project", str(self.project), *extra], text=True, capture_output=True)
        success = run("--frame", "4", "--fps", "60", "--cell-size", "4")
        self.assertEqual(success.returncode, 0)
        self.assertEqual(json.loads(success.stdout)["frame"], 4)
        self.assertEqual(json.loads(success.stdout)["location"]["cell"], [1, 1, -1])
        self.assertEqual(run("--cell-size", "0").returncode, 2)
        self.assertNotIn(str(self.root), success.stdout)
        self.assertNotIn("hidden", success.stdout)
        fail = run("--frame", str(self.root))
        self.assertEqual(fail.returncode, 2)
        self.assertNotIn(str(self.root), fail.stderr + fail.stdout)


if __name__ == "__main__":
    unittest.main()
