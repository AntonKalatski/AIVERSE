#!/usr/bin/env python3
"""Tests of the mod author tool (tools/mods/aiverse_mod.py). The C++ side (tests/mods/mods_test.cpp) checks that the
engine accepts what this tool signs; with AIVERSE_MODS_TEST_BIN it also runs the engine check on a signed mod here."""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
import zipfile

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parent))
import aiverse_mod as tool  # noqa: E402


class ModToolTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root = Path(self.tmp.name)
        self.mod = self.root / "bigger-tanks"
        tool.new(self.mod, "bigger-tanks", "demo", "Bigger tanks", ">=1.0.0 <2.0.0")

    def tearDown(self):
        self.tmp.cleanup()

    def write(self, rel, text):
        p = self.mod / rel
        p.parent.mkdir(parents=True, exist_ok=True)
        p.write_text(text, encoding="utf-8")

    def test_permissions_follow_files(self):
        self.assertEqual(tool.permission_for("files/models/tank.glb"), "assets")
        self.assertEqual(tool.permission_for("files/maps/a.json"), "data")
        self.assertEqual(tool.permission_for("files/ui/menu.lua"), "ui")
        self.assertEqual(tool.permission_for("patches/rules.json"), "data")
        self.assertEqual(tool.permission_for("logic/income.twin.lua"), "logic")
        for bad in ("files/game.json", "files/native/a.cpp", "files/scripts/ai.lua", "files/../x", "patches/a.txt",
                    "files/content.rpak", "logic/sub/x.twin.lua", "files/mods/other/mod.json"):
            self.assertIsNone(tool.permission_for(bad), bad)

    def test_manifest_sign_verify_pack(self):
        self.write("files/models/tank.glb", "model")
        self.write("patches/rules.json", '{"types":{"tank":{"hp":150}}}')
        self.write("README.md", "hello")
        m, stale = tool.manifest(self.mod)
        self.assertFalse(stale)
        self.assertEqual(m["permissions"], ["assets", "data"])
        self.assertEqual(sorted(m["files"]), ["README.md", "files/models/tank.glb", "patches/rules.json"])
        self.assertEqual(tool.check(self.mod), [])
        key = self.root / "author.key"
        public = tool.keygen(key)
        self.assertEqual(oct(key.stat().st_mode & 0o777), "0o600")
        with self.assertRaises(SystemExit):
            tool.keygen(key)
        tool.sign(self.mod, tool.read_key(key))
        trust = self.root / "trust.json"
        trust.write_text(json.dumps({"schema": 3, "authors": [{"name": "Studio", "keys": [public]}]}), encoding="utf-8")
        r = tool.verify(self.mod, trust)
        self.assertTrue(r["valid"] and r["signed"] and r["trusted"])
        self.assertEqual(r["author"], "Studio")
        # Any change after signing breaks the signature or the digests.
        self.write("files/models/tank.glb", "changed")
        self.assertFalse(tool.verify(self.mod, trust)["valid"])
        _, stale = tool.manifest(self.mod)
        self.assertTrue(stale)
        r = tool.verify(self.mod, trust)
        self.assertFalse(r["signed"])
        tool.sign(self.mod, tool.read_key(key))
        out = self.root / "mod.zip"
        names = tool.pack(self.mod, out)
        self.assertIn("mod.sig", names)
        with zipfile.ZipFile(out) as z:
            self.assertIn("bigger-tanks/mod.json", z.namelist())
        with self.assertRaises(SystemExit):
            tool.pack(self.mod, out)

    def test_refuses_unlisted_and_forbidden(self):
        self.write("files/models/a.png", "x")
        self.assertTrue(any("not listed" in p for p in tool.check(self.mod)))
        self.write("files/native/x.cpp", "int x;")
        with self.assertRaises(SystemExit):
            tool.manifest(self.mod)

    def test_engine_accepts_signature(self):
        exe = os.environ.get("AIVERSE_MODS_TEST_BIN")
        if not exe:
            self.skipTest("AIVERSE_MODS_TEST_BIN not set")
        self.write("files/models/tank.glb", "model")
        tool.manifest(self.mod)
        key = self.root / "author.key"
        public = tool.keygen(key)
        tool.sign(self.mod, tool.read_key(key))
        game = self.root / "game.json"
        game.write_text(json.dumps({"id": "demo", "version": "1.2.0",
                                    "mods": {"enabled": True, "authors": [{"name": "Studio", "keys": [public]}]}}), encoding="utf-8")
        r = subprocess.run([exe, "--resolve", str(self.root), str(game)], capture_output=True, text=True)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertIn('"signedBy": "Studio"', r.stdout)
        # Tampering after signing: the engine refuses the mod.
        (self.mod / "mod.json").write_text((self.mod / "mod.json").read_text().replace("Bigger tanks", "Other"), encoding="utf-8")
        r = subprocess.run([exe, "--resolve", str(self.root), str(game)], capture_output=True, text=True)
        self.assertNotEqual(r.returncode, 0)


if __name__ == "__main__":
    unittest.main()
