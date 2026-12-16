"""Local-only candidate search for known PULSE labels."""
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

TOOL = Path(__file__).resolve().parents[2] / "tools/pulse/resolve.py"
sys.path.insert(0, str(TOOL.parent))
import resolve


class SourceResolution(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory(dir=Path.cwd())
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.game = self.root / "game"
        self.engine = self.root / "source"
        (self.game / "scripts").mkdir(parents=True)
        (self.game / "game.json").write_text("{}")
        (self.engine / "engine/game/lua").mkdir(parents=True)
        (self.engine / "engine/game/lua/waves.lua").write_text("function f() end")
        (self.engine / "engine/game/setup.cpp").write_text(
            'sim.addSystem("economy", run);\n'
            'sim.insertSystem(1, SystemAccess::named("private.mod"), run);')
        (self.game / "scripts/foo.lua").write_text("-- ignored\nfunction f() end")
        (self.game / "rules.json").write_text(
            '{"types": {\n"zz":{},\n"aa":{"view":{"model":"hidden"}}}}')

    def test_native_labels_and_preserved_type_order(self):
        labels = ["lua.sim.08e9b1bea05be5b8.L2", "lua.sim.ce99e529bcd707f3.L1",
                  "ecs.economy", "ecs.id.c0576ab04a4abdfa", "resource.type.1", "type.0"]
        doc = resolve.resolve(labels, self.game, self.engine)
        self.assertFalse(doc["limited"])
        hints = doc["candidates"]
        self.assertEqual(hints[labels[0]], [{"root": "project", "path": "scripts/foo.lua", "line": 2}])
        self.assertEqual(hints[labels[1]][0]["path"], "engine/game/lua/waves.lua")
        self.assertEqual(hints[labels[2]][0]["line"], 1)
        self.assertEqual(hints[labels[3]][0]["line"], 2)
        self.assertEqual(hints[labels[4]][0]["line"], 3)
        self.assertEqual(hints[labels[5]][0]["line"], 2)
        for value in (str(self.root), "private.mod", "hidden", "function f", "zz"):
            self.assertNotIn(value, json.dumps(doc))

    def test_unmatched_and_composed_are_unknown(self):
        for text in ('{"types":{"x":{}},"include":"other.json"}',
                     '{"types":{"x":{"abstract":true}}}', '{"types":{"x":{}},"designs":[]}',
                     '{"types":{"x":{},"x":{}}}', '{"types":{"x":{"extends":"other"}}}'):
            (self.game / "rules.json").write_text(text)
            doc = resolve.resolve(["type.0", "lua.sim.08e9b1bea05be5b8.L3", "ecs.economy"], self.game)
            self.assertTrue(all(not hints for hints in doc["candidates"].values()))
        (self.game / "game.json").write_text('{"rules":"another.json"}')
        (self.game / "another.json").write_text('{"types":{"first":{}}}')
        self.assertFalse(resolve.resolve(["type.0"], self.game)["candidates"]["type.0"])

    def test_reject_links_limits_and_excessive_candidates(self):
        source = self.root / "outside.cpp"
        source.write_text('sim.addSystem("economy", run);')
        link = self.game / "linked.cpp"
        try:
            link.symlink_to(source)
            (self.game / "linked").symlink_to(self.engine, target_is_directory=True)
        except OSError:
            self.skipTest("symlinks unavailable")
        self.assertEqual(resolve.resolve(["ecs.economy"], self.game)["candidates"]["ecs.economy"], [])
        with self.assertRaises(ValueError):
            resolve.resolve(["ecs.economy"], self.game / "linked")
        (self.game / "setup.cpp").write_text('sim.addSystem("economy", run);\n' * 10)
        doc = resolve.resolve(["ecs.economy"], self.game)
        self.assertTrue(doc["limited"])
        self.assertEqual(len(doc["candidates"]["ecs.economy"]), 8)

    def test_hardlinked_registration_is_excluded(self):
        import os
        source = self.root / "shared.cpp"
        source.write_text('sim.addSystem("economy", run);')
        try:
            os.link(source, self.game / "linked.cpp")
        except OSError:
            self.skipTest("hard links unavailable")
        self.assertEqual(resolve.resolve(["ecs.economy"], self.game)["candidates"]["ecs.economy"], [])

    def test_cli_and_refusals(self):
        with self.assertRaises(ValueError):
            resolve.resolve(["type.0"] * 33, self.game)
        for label in ("ecs../secret", "ecs.id.nothex", "type.65536", "type.01", "lua.ui.a.L3",
                      "ecs.economy\n", "a" * 64):
            with self.assertRaises(ValueError):
                resolve.resolve([label], self.game)
        def run(*args):
            return subprocess.run([sys.executable, "-B", str(TOOL), *map(str, args)],
                                  stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
        cmd = run("type.0", "--project", self.game)
        self.assertEqual(cmd.returncode, 0)
        self.assertEqual(json.loads(cmd.stdout)["candidates"]["type.0"][0]["index"], 0)
        for args in (("type.0", "--project", self.root / "secret"),
                     ("type.0", "--rejected", self.root / "secret")):
            cmd = run(*args)
            self.assertEqual(cmd.returncode, 2)
            self.assertNotIn("secret", cmd.stdout + cmd.stderr)
            self.assertNotIn(str(self.root), cmd.stdout + cmd.stderr)


if __name__ == "__main__":
    unittest.main()
