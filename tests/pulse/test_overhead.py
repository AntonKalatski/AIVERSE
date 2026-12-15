"""Repeated macOS callback observations with a synthetic trace and real flight verification."""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools/pulse"))
import overhead
sys.path.insert(0, str(Path(__file__).resolve().parent))
from test_experiment import sample


class Overhead(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory(dir=Path.cwd())
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        (self.root / "game.json").write_text("{}")
        self.opts = overhead.parser().parse_args([
            "--client", sys.executable, "--project", str(self.root), "--out", str(self.root / "measure"),
            "--bounds", "0", "-1", "40", "1", "--duration", "240", "--distance", "10"])
        self.order = []
        self.failure = None
        self.values = [8, 10, 11, 9] * 3
        self.route = None
        for manager in (patch.object(overhead.sys, "platform", "darwin"),
                        patch("overhead.subprocess.run", side_effect=self.client)):
            manager.start()
            self.addCleanup(manager.stop)

    def client(self, command, *, env, cwd, stdin, stdout, stderr, check, timeout):
        self.assertTrue(check)
        self.assertEqual(env["AIVERSE_EXIT_AFTER_FRAMES"], "420")
        self.assertEqual(env["AIVERSE_FRAME_TRACE"], "1")
        self.assertNotIn("AIVERSE_PULSE_ROUTE", env)
        if self.route is None:
            self.route = env["AIVERSE_CAM_FLY"]
        self.assertEqual(env["AIVERSE_CAM_FLY"], self.route)
        variant = "B" if "AIVERSE_PULSE_CAPTURE" in env else "A"
        self.order.append(variant)
        n = len(self.order)
        value = self.values[n - 1]
        failed = self.failure if n == 6 else None
        if failed == "client":
            raise subprocess.TimeoutExpired(command, timeout)
        windows = [999, value - .5, value + .5, 800]
        if failed == "timing_windows":
            windows = windows[:2]
        for mean in windows:
            stderr.write(f"[mac-frame] avg/120 events=0.1 ms editor={mean:.3f} ms end=1.0 ms\n".encode())
        if variant == "B" and failed != "capture":
            path = Path(env["AIVERSE_PULSE_CAPTURE"])
            self.assertEqual(path.name, f"{n}-B.jsonl")
            with path.open("x") as stream:
                for i in range(418):
                    row = sample(i, 10)
                    row["ctx"]["eye"][0] = row["ctx"]["pose"]["target"][0] = min(1, i / 240) * 40
                    if failed == "pose" and i == 150:
                        row["ctx"]["pose"]["target"][0] += 1
                    if failed == "event" and i == 160:
                        row["ctx"]["events"].append("rain")
                    if failed == "quality":
                        row["ctx"]["postfx"] = 1
                    print(json.dumps(row), file=stream)
        if failed == "identity":
            (self.root / "game.json").write_text('{"other":true}')
        return subprocess.CompletedProcess(command, 0)

    def test_single_block_backwards_compatible(self):
        with patch.dict(os.environ, {"AIVERSE_PULSE_CAPTURE": "unrelated", "AIVERSE_PULSE_ROUTE": "other"}):
            result = overhead.measure(self.opts)
        self.assertEqual(self.order, list("ABBA"))
        self.assertEqual(result["runs"][0]["windowMeansMs"], [7.5, 8.5])
        self.assertEqual(result["pairedDeltaMs"], [2, 2])
        self.assertEqual(result["repeatDeltaMs"], [1, 1])
        self.assertEqual(result["summary"]["status"], "insufficient_repeats")
        self.assertFalse(result["summary"]["sufficientRepeats"])
        self.assertEqual(result["routeCheck"]["a"], "requestedOnly")
        text = (self.opts.out / "overhead.json").read_text()
        self.assertNotIn(str(self.root), text)
        self.assertEqual(json.loads(text), result)
        with self.assertRaises(FileExistsError):
            overhead.measure(self.opts)

    def test_repeated_and_noisy(self):
        self.opts.series = 3
        result = overhead.measure(self.opts)
        self.assertEqual(self.order, list("ABBA" * 3))
        self.assertEqual(result["pairedDeltaMs"], [2, 2] * 3)
        self.assertEqual(result["summary"]["medianPairedDeltaMs"], 2)
        self.assertEqual(result["summary"]["pairedMadMs"], 0)
        self.assertEqual(result["summary"]["medianAbsRepeatDeltaMs"], 1)
        self.assertEqual(result["summary"]["status"], "consistent_direction")
        noisy = overhead._summary([2, -1, 2, 3, 100, 1], [0] * 6)
        self.assertEqual(noisy["medianPairedDeltaMs"], 2)
        self.assertEqual(noisy["status"], "noisy")
        self.assertEqual(overhead._summary([1] * 6, [2] * 6)["status"], "noisy")
        self.assertEqual(overhead._summary([0] * 6, [0] * 6)["status"], "noisy")

    def test_partial_or_mismatched_later_block_never_publishes_success(self):
        self.opts.series = 2
        for error in ("client", "capture", "timing_windows", "pose", "event", "quality", "identity"):
            with self.subTest(error=error):
                self.order.clear()
                self.failure = error
                self.opts.out = self.root / error
                with self.assertRaises(overhead.Incomplete):
                    overhead.measure(self.opts)
                self.assertFalse((self.opts.out / "overhead.json").exists())
                result = json.loads((self.opts.out / "incomplete.json").read_text())
                self.assertEqual(result["completedRuns"], 8 if error == "identity" else 5)
                self.assertEqual(result["stage"], "route_or_context" if error in {"pose", "event", "quality"} else error)
                self.assertNotIn("summary", result)

    def test_bounds_before_launch(self):
        self.opts.isolated_gl = True
        with self.assertRaises(ValueError):
            overhead.measure(self.opts)
        self.opts.isolated_gl = False
        for series in (0, 13):
            self.opts.series = series
            with self.assertRaises(ValueError):
                overhead.measure(self.opts)
        self.assertFalse(self.order)
        self.assertFalse(self.opts.out.exists())


if __name__ == "__main__":
    unittest.main()
