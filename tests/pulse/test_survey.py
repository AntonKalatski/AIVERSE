"""Offline flight plan, recording and restricted report transport contracts."""
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools/pulse"))
import survey
from test_experiment import sample


class Survey(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory(dir=Path.cwd())
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        (self.root / "game.json").write_text("{}")
        self.opts = survey.parser().parse_args([
            "--client", sys.executable, "--project", str(self.root), "--out", str(self.root / "result"),
            "--bounds", "0", "-5", "60", "5", "--duration", "60", "--rows", "2",
            "--device", "lab", "--distance", "10"])
        self.corrupt = False

    def fake(self, command, *, env, **kwargs):
        self.assertEqual(env["AIVERSE_SEED"], "1")
        self.assertEqual(env["AIVERSE_ADAPTIVE"], "off")
        self.assertNotIn("AIVERSE_PULSE_ROUTE", env)
        capture = Path(env["AIVERSE_PULSE_CAPTURE"])
        reverse = capture.name == "lane-01.jsonl"
        with capture.open("x") as stream:
            for i in range(238):
                f = sample(i, 38 if i == 18 else 7)
                ctx = f["ctx"]
                x = min(i, 60)
                ctx["pose"]["target"] = [60-x if reverse else x, 0, 2.5 if reverse else -2.5]
                if self.corrupt and reverse and i == 19:
                    ctx["pose"]["target"][0] += 10
                print(json.dumps(f), file=stream)
        return subprocess.CompletedProcess(command, 0)

    def test_serpentine(self):
        with patch("survey.subprocess.run", side_effect=self.fake):
            data = survey.run(self.opts)
            with self.assertRaises(FileExistsError):
                survey.run(self.opts)
        data["lanes"][0]["private"] = "ignored"
        report = survey.snapshot(data)
        self.assertNotIn("ignored", json.dumps(report))
        self.assertEqual(report["summary"], {"rows": 2, "fps": 60, "frames": 122, "overBudget": 2})
        self.assertEqual([r["startX"] for r in report["lanes"]], [0, 60])
        self.assertEqual([r["z"] for r in report["lanes"]], [-2.5, 2.5])
        self.assertEqual(report["lanes"][0]["worstFrame"], 20)
        self.assertTrue((self.opts.out / "survey.json").is_file())
        data["lanes"][0]["p95Ms"] = float("nan")
        with self.assertRaises(ValueError):
            survey.snapshot(data)

    def test_mismatch_and_bounds(self):
        self.corrupt = True
        with patch("survey.subprocess.run", side_effect=self.fake), self.assertRaises(ValueError):
            survey.run(self.opts)
        self.assertFalse((self.opts.out / "survey.json").exists())
        for key, value in [("rows", 33), ("bounds", [1, 0, 1, 1]), ("yaw", float("inf")),
                           ("device", "private/name"), ("duration", 0), ("pitch", 90)]:
            with patch.object(self.opts, key, value), self.assertRaises(ValueError):
                list(survey.flights(self.opts))


if __name__ == "__main__":
    unittest.main()
