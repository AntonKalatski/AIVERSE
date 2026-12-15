"""Local deterministic ABBA harness, with simulated GameClient process boundaries."""
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools/pulse"))
import reproduce
from test_experiment import sample


class Reproduction(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory(dir=Path.cwd())
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        (self.root / "game.json").write_text("{}")
        self.opts = reproduce.parser().parse_args([
            "--client", sys.executable, "--project", str(self.root), "--out", str(self.root / "result"),
            "--bounds", "0", "-5", "60", "5", "--duration", "60", "--rows", "1",
            "--device", "lab", "--distance", "10"])
        self.order = []
        self.alter = None
        self.times = [34, 15, 13, 35]
        client = patch("reproduce.subprocess.run", side_effect=self.fake)
        client.start()
        self.addCleanup(client.stop)

    def fake(self, command, *, env, cwd, stdin, stdout, stderr, timeout):
        self.assertEqual((stdin, stdout, stderr), (subprocess.DEVNULL,) * 3)
        self.assertEqual(command[1:8], ["--project", str(self.root.resolve()), "--map", "0",
                                        "--spectate", "--size", "960x540"])
        extra = ["--gfx", "gl"] if self.opts.isolated_gl else []
        if self.opts.replay:
            extra.extend(["--pulse-replay", str(self.opts.replay.resolve())])
            self.assertEqual(env["AIVERSE_PULSE_REPLAY_SHA256"], reproduce._digest(self.opts.replay))
        else:
            self.assertNotIn("AIVERSE_PULSE_REPLAY_SHA256", env)
        self.assertEqual(command[8:], extra)
        self.assertEqual(env["AIVERSE_PULSE_GPU"], "isolated" if self.opts.isolated_gl else "1")
        self.assertEqual(env.get("AIVERSE_GLES_GPU_TIMING"),
                         "1" if self.opts.isolated_gl and sys.platform == "linux" else None)
        path = Path(env["AIVERSE_PULSE_CAPTURE"])
        discovery = "AIVERSE_CAM_FLY" in env
        if not discovery:
            route = Path(env["AIVERSE_PULSE_ROUTE"])
            rows = [json.loads(row) for row in route.read_text().splitlines()]
            self.assertEqual(len(rows), 61)  # excludes the asynchronous readback tail
            self.assertEqual(route.parent, cwd)
            self.assertNotIn("private", route.read_text())
            self.order.append(command[0])
        with path.open("x") as stream:
            for i in range(238 if discovery else 61):
                ms = (36 if discovery else self.times[len(self.order) - 1]) if i == 18 else 7
                f = sample(i, ms)
                f["ctx"]["pose"]["target"] = [min(i, 60), 0, 0]
                f["ctx"]["private"] = "unused"
                if self.opts.replay:
                    f["ctx"]["events"].append("playback")
                if not discovery:
                    f["ctx"]["routeFrame"] = f["f"]
                    self.assertEqual(rows[i]["ctx"]["pose"], f["ctx"]["pose"])
                    if self.alter and i == 21:
                        self.alter(f["ctx"])
                print(json.dumps(f), file=stream)
        return subprocess.CompletedProcess(command, 0)

    @patch.object(sys, "platform", "linux")
    def test_explicit_gl_on_restart(self):
        self.opts.isolated_gl = True
        result = reproduce.run(self.opts)
        self.assertEqual(result["gpuMode"], "isolated")
        self.opts.survey = self.opts.out / "discovery/survey.json"
        self.opts.bounds = None
        self.opts.out = self.root / "no-gl"
        self.opts.isolated_gl = False
        with self.assertRaises(ValueError):
            reproduce.run(self.opts)
        self.assertEqual(len(self.order), 4)
        legacy = json.loads(self.opts.survey.read_text())
        legacy.pop("gpuMode")
        self.opts.survey.write_text(json.dumps(legacy))
        self.opts.out = self.root / "legacy"
        self.order.clear()
        self.assertEqual(reproduce.run(self.opts)["gpuMode"], "1")

    def test_build_comparison(self):
        other = self.root / "client 2.exe"
        other.write_bytes(b"synthetic executable")
        other.chmod(0o700)
        self.opts.candidate = other
        report = reproduce.run(self.opts)
        summary = report["summary"]
        self.assertEqual(summary["status"], "improved")
        self.assertFalse(summary["sameBuild"])
        self.assertEqual((summary["frame"], summary["tick"], summary["ms"]), (20, 18, 36))
        self.assertEqual(summary["mode"], "camera")
        self.assertEqual([p["deltaMs"] for p in report["pairs"]], [-19, -22])
        self.assertNotIn(str(self.root), json.dumps(report))
        self.assertEqual(json.loads((self.opts.out / "reproduction.json").read_text()), report)
        a, b = str(self.opts.client.resolve()), str(other.resolve())
        self.assertEqual(self.order, [a, b, b, a])
        with self.assertRaises(FileExistsError):
            reproduce.run(self.opts)

    def test_restart_from_survey_and_trusted_replay(self):
        self.opts.replay = self.root / "accepted.rpl"
        self.opts.replay.write_bytes(b"trusted match")
        self.times = [32, 34, 35, 36]
        report = reproduce.run(self.opts)
        self.assertEqual(report["summary"]["status"], "reproduced")
        self.assertEqual(report["summary"]["mode"], "matchAndCamera")
        self.assertTrue(report["replaySha256"])
        path = self.opts.out / "discovery/survey.json"
        data = json.loads(path.read_text())
        data.update(client="untrusted", command="ignored", replay="ignored")
        data["lanes"][0]["file"] = "ignored"
        path.write_text(json.dumps(data))
        self.opts.bounds, self.opts.survey = None, path
        self.opts.out = self.root / "same"
        self.opts.row, self.opts.frame = 0, 20
        self.order.clear()
        self.times = [8, 8, 10, 7]
        rerun = reproduce.run(self.opts)
        self.assertEqual(rerun["summary"]["status"], "notReproduced")
        self.assertEqual(self.order, [str(self.opts.client.resolve())] * 4)
        self.assertNotIn("ignored", json.dumps(rerun))
        self.opts.out = self.root / "altered"
        self.opts.replay.write_bytes(b"changed")
        with self.assertRaises(ValueError):
            reproduce.run(self.opts)
        self.opts.replay.write_bytes(b"trusted match")
        self.opts.out = self.root / "corrupted"
        data["lanes"][0]["routeSha256"] = "a"*64
        path.write_text(json.dumps(data))
        with self.assertRaises(ValueError):
            reproduce.run(self.opts)
        self.assertEqual(len(self.order), 4)

    def test_mismatch_and_unavailable(self):
        for i, patch_ctx in enumerate([dict(tick=42), dict(events=["event"]), dict(events=["playback"]),
                                       dict(shadows=0), dict(routeFrame=0), dict(eye=[0, 0, 0]),
                                       dict(events=["playback_mismatch"])]):
            self.opts.out = self.root / f"bad{i}"
            self.order.clear()
            self.alter = lambda ctx: ctx.update(patch_ctx)
            with self.assertRaises(ValueError):
                reproduce.run(self.opts)
            self.assertFalse((self.opts.out / "reproduction.json").exists())
        self.opts.frame = 63
        self.opts.out = self.root / "tail"
        with self.assertRaises(ValueError):
            reproduce.run(self.opts)
        self.opts.survey = self.root / "bad0/discovery/survey.json"
        with self.assertRaises(ValueError):
            reproduce.run(self.opts)

    def test_control_variation(self):
        for times, same, status in [([35, 12, 12, 12], False, "unstable"),
                                    ([36, 36, 34, 35], False, "unchanged"),
                                    ([35, 60, 58, 36], False, "regressed"),
                                    ([35, 12, 12, 36], True, "unstable"),
                                    ([35, 20, 34, 39], False, "unstable")]:
            result = reproduce.verdict(dict(budgetMs=16, ms=35, sameBuild=same), [dict(ms=x) for x in times])
            self.assertEqual(result, status)


if __name__ == "__main__":
    unittest.main()
