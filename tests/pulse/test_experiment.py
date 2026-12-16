"""Verify the ABBA runner against isolated synthetic GameClient captures."""
import json
import math
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools/pulse"))
from analyze import analyze
from experiment import DETAIL, LEVELS, observed, parser, run, variable

ROUTE = "0,0,10,45,0>40,0,10,45,0@40"


def sample(i, ms):
    x = min(i, 40)
    pose = dict(v=1, target=[x, 0, 0], distance=10, pitch=45/57.2958, yaw=0, fovY=1,
                near=.5, far=2000, halfHeight=0, aspect=0, ortho=False, shift=[0, 0], size=[960, 540])
    return {"f": i + 2, "serial": i + 700, "startup": False, "ms": ms,
            "ctx": {"region": "map.0", "pose": pose, "eye": [x, 10 * math.sin(pose["pitch"]),
                    10 * math.cos(pose["pitch"])], "yaw": 0, "events": ["first_view"] if not i else [],
                    "tick": i, "shadows": 3, "postfx": 2}}


class Experiment(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory(dir=Path.cwd())
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        (self.root / "game.json").write_text("{}")
        self.opts = parser().parse_args([
            "--client", sys.executable, "--project", str(self.root), "--out", str(self.root / "new run"),
            "--route", ROUTE, "--setting", "shadows", "--a", "high", "--b", "off",
            "--frames", "72", "--warmup", "20"])
        self.order = []
        self.alter = None
        self.startup_pose = False
        client = mock.patch("experiment.subprocess.run", side_effect=self.fake_client)
        client.start()
        self.addCleanup(client.stop)

    def fake_client(self, command, *, env, cwd, stdin, stdout, stderr, timeout):
        self.assertEqual(command[1:], ["--project", str(self.root.resolve()), "--map", "0",
                                        "--spectate", "--size", "960x540"])
        self.assertEqual(env["AIVERSE_SEED"], str(self.opts.seed))
        self.assertEqual(env["AIVERSE_BACKGROUND"], "1")
        self.assertEqual(env["AIVERSE_NO_FOCUS"], "1")
        self.assertEqual(env["AIVERSE_ADAPTIVE"], "off")
        self.assertEqual("AIVERSE_EAGER_LOADING" in env, self.opts.eager_loading)
        self.assertEqual(env["AIVERSE_PULSE_THRESHOLD_MS"], "0")
        detail = self.opts.setting in DETAIL
        self.assertEqual("AIVERSE_SCREENSHOT" in env, detail)
        self.assertEqual(timeout, 120)
        self.assertEqual(stdout, subprocess.DEVNULL)
        self.assertEqual(stderr, subprocess.DEVNULL)
        self.assertEqual(stdin, subprocess.DEVNULL)
        capture = Path(env["AIVERSE_PULSE_CAPTURE"])
        self.assertEqual(capture.parent, cwd)
        self.assertFalse(capture.exists())
        self.assertEqual(env["AIVERSE_EXIT_AFTER_FRAMES"], "71" if detail and self.opts.capture else "72")
        level = env[variable(self.opts.setting)]
        if detail:
            pixel = bytes([255 if level == "high" else 0, 0, 0])
            Path(env["AIVERSE_SCREENSHOT"]).write_bytes(b"P6\n1 1\n255\n" + pixel)
        self.order.append(level)
        replay = bool(self.opts.capture)
        if replay:
            self.assertEqual(env["AIVERSE_PULSE_ROUTE"], str(self.opts.capture.resolve()))
            self.assertNotIn("AIVERSE_CAM_FLY", env)
        else:
            self.assertEqual(env["AIVERSE_CAM_FLY"], ROUTE)
            self.assertNotIn("AIVERSE_PULSE_ROUTE", env)
        current = len(self.order)
        with capture.open("x") as f:
            print(json.dumps({"f": 1, "ms": 500, "startup": True}), file=f)
            for i in range(70 if replay else 72):
                ms = (22, 14, 12, 24)[current-1] if 20 <= i < 70 else 1000
                row = sample(i, ms)
                if self.startup_pose:
                    row["startup"] = i == 0
                    row["ctx"]["events"] = ["first_view"] if i == 1 else []
                if detail:
                    row["ctx"].update(lod=1, textures=3)
                row["ctx"][self.opts.setting] = observed(self.opts.setting, level)
                if replay:
                    row["ctx"]["routeFrame"] = row["f"]
                if self.alter and current == 2 and i == 30:
                    self.alter(row)
                print(json.dumps(row), file=f)
                if i != 30 or current != 2:
                    print(json.dumps({"gpu": row["serial"], "ms": ms / 2}), file=f)
        return subprocess.CompletedProcess(command, 0)

    def test_control_frames(self):
        self.opts.eager_loading = True
        self.opts.setting, self.opts.b = "lod", "low"
        report = run(self.opts)
        self.assertEqual(report["visual"], {"pairRatios": [1, 1], "controlRatios": [0, 0], "threshold": 16})
        self.assertTrue((self.opts.out / "diff-1-2.png").is_file())
        self.assertEqual(report["fixedQuality"], dict(shadows=3, postfx=2, textures=3))

    def test_replay_final_pose(self):
        self.opts.setting, self.opts.b = "lod", "medium"
        self.opts.capture = self.root / "source.jsonl"
        self.opts.capture.write_text("".join(json.dumps(sample(i, 20)) + "\n" for i in range(70)))
        report = run(self.opts)
        self.assertEqual(report["frames"], 71)
        self.assertEqual(report["runs"][0]["lastFrame"], 70)

    def test_texture_control_and_setting(self):
        self.opts.setting = "textures"
        with self.assertRaisesRegex(ValueError, "low, medium"):
            run(self.opts)
        self.opts.b = "medium"
        self.alter = lambda row: row["ctx"].update(lod=.75)
        with self.assertRaisesRegex(ValueError, "uncontrolled lod"):
            run(self.opts)
        self.order.clear()
        self.opts.out = self.root / "ignored"
        self.alter = lambda row: row["ctx"].update(textures=3)
        with self.assertRaisesRegex(ValueError, "not observed"):
            run(self.opts)

    def test_order_warmup_and_readback(self):
        with mock.patch.dict(os.environ, {"AIVERSE_SEED": "999", "AIVERSE_SHADOWS": "medium", "AIVERSE_SCREENSHOT": "unused"}):
            result = run(self.opts)
        self.assertEqual(self.order, ["high", "off", "off", "high"])
        self.assertEqual(result["seed"], "1")
        self.assertEqual(result["confidence"], "descriptive")
        self.assertEqual(result["runs"][0]["summary"]["frames"], 50)
        self.assertEqual(result["runs"][0]["summary"]["peakMs"], 22)
        self.assertEqual(result["pairs"][0]["deltaP95Ms"], -8)
        self.assertIsNone(result["pairs"][0]["deltaGpuP95Ms"])
        self.assertEqual(result["pairs"][1]["deltaP95Ms"], -12)
        self.assertEqual(result["pairs"][1]["deltaGpuP95Ms"], -6)
        self.assertEqual(result["control"], {"aDeltaP95Ms": 2, "bDeltaP95Ms": -2})
        report = (self.opts.out / "report.json").read_text()
        self.assertNotIn(str(self.root), report)
        self.assertEqual(json.loads(report), result)
        with self.assertRaises(FileExistsError):
            run(self.opts)
        self.assertEqual(len(self.order), 4)

    def test_startup_pose_is_validated_but_not_measured(self):
        self.startup_pose = True
        result = run(self.opts)
        self.assertEqual(result["runs"][0]["summary"]["frames"], 49)
        self.assertEqual(result["runs"][0]["firstFrame"], 23)
        self.opts.out = self.root / "wrong start"
        self.order.clear()
        with mock.patch("experiment._fly", return_value=([(1, 0, 10, 45, 0), (40, 0, 10, 45, 0)], 40)):
            with self.assertRaisesRegex(ValueError, "pose at frame 2"):
                run(self.opts)

    def test_recorded_route_and_postfx(self):
        self.opts.setting = "postfx"
        self.opts.capture = self.root / "original.jsonl"
        self.opts.route = None
        self.opts.capture.write_text("".join(json.dumps(sample(i, 12)) + "\n" for i in range(70)))
        result = run(self.opts)
        self.assertEqual(result["fixedQuality"], {"shadows": 3})
        self.assertTrue(result["sameObservedRoute"])
        self.assertIn("captureSha256", result)

    def test_replay_rejects_misaligned_frame_references(self):
        self.opts.capture = self.root / "original.jsonl"
        self.opts.route = None
        self.opts.capture.write_text("".join(json.dumps(sample(i, 12)) + "\n" for i in range(70)))
        self.alter = lambda f: f["ctx"].update(routeFrame=999)
        with self.assertRaises(ValueError):
            run(self.opts)
        self.assertFalse((self.opts.out / "report.json").exists())

    def test_client_failure_leaves_no_report(self):
        with mock.patch("experiment.subprocess.run", return_value=subprocess.CompletedProcess([], 1)):
            with self.assertRaises(ValueError):
                run(self.opts)
        self.assertFalse((self.opts.out / "report.json").exists())

    def test_abort_if_unmatched(self):
        for i, change in enumerate((
            lambda f: f["ctx"]["pose"].update(aspect=1),
            lambda f: f["ctx"].update(eye=[1, 0, 2]),
            lambda f: f["ctx"].update(shadows=1),
            lambda f: f["ctx"].update(postfx=0),
            lambda f: f["ctx"].update(tick=40),
            lambda f: f["ctx"].update(events=["rain"]),
            lambda f: f["ctx"].update(region="map.1"),
            lambda f: f.update(f=6000),
        )):
            with self.subTest(case=i):
                self.order.clear()
                self.alter = change
                self.opts.out = self.root / f"case{i}"
                with self.assertRaises(ValueError):
                    run(self.opts)
                self.assertEqual(len(self.order), 2)
                self.assertFalse((self.opts.out / "report.json").exists())

    def test_refuse_arbitrary_options_before_launch(self):
        for field, value in (("setting", "PATH"), ("a", "off"), ("b", "unknown"), ("frames", 1801), ("seed", 0), ("seed", 1 << 64),
                             ("route", ROUTE + ";bad"), ("route", ROUTE.replace("@40", "@0")),
                             ("timeout", 0), ("warmup", -1), ("size", "0x0")):
            with self.subTest(field=field), mock.patch.object(self.opts, field, value):
                with self.assertRaises(ValueError):
                    run(self.opts)
                self.assertFalse(self.order)
                self.assertFalse(self.opts.out.exists())

    def test_pose_validation_and_ordered_comparison(self):
        def rows(*frames):
            return [json.dumps(f) for f in frames]

        left, right = sample(0, 9), sample(1, 10)
        pair = rows(left, right)
        detail = analyze(pair, view="frame", frame=2)
        self.assertEqual(detail["frame"]["ctx"]["pose"], left["ctx"]["pose"])
        same = analyze(pair, view="compare", baseline=pair)["compare"]
        self.assertTrue(same["sameObservedRoute"])
        swapped = analyze(pair, view="compare", baseline=pair[::-1])["compare"]
        self.assertTrue(swapped["sameObservedMix"])
        self.assertFalse(swapped["sameObservedRoute"])
        del left["ctx"]["pose"]
        old = analyze(rows(left, right), view="compare", baseline=pair)["compare"]
        self.assertIsNone(old["sameObservedRoute"])
        for field, value in (("size", [0, 1]), ("ortho", 1), ("v", 2), ("near", 5000),
                             ("pitch", math.inf), ("target", [1]), ("yaw", True)):
            with self.subTest(field=field):
                bad = sample(0, 4)
                bad["ctx"]["pose"][field] = value
                with self.assertRaises(ValueError):
                    analyze(rows(bad))


if __name__ == "__main__":
    unittest.main()
