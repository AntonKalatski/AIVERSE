"""Synthetic baseline review, explicit approval and read-only CI comparisons."""
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools/pulse"))
import baseline
import survey
from test_experiment import sample


class Baseline(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory(dir=Path.cwd())
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.paths = [self.flight("a", 9), self.flight("b", 9.25)]
        self.hashes = [hashlib.sha256(path.read_bytes()).hexdigest() for path in self.paths]
        self.out = self.root / "installed"

    def flight(self, name, ms, peak=0):
        folder = self.root / name
        folder.mkdir()
        path = folder / "lane-00.jsonl"
        with path.open("x") as file:
            for i in range(60):
                print(json.dumps(sample(i, peak if peak and i == 22 else ms)), file=file)
        frames, digest = survey._capture(path, 0)
        data = dict(schema=1, view="survey", fps=60, map=0, size="960x540", seed="1",
                    gameJsonSha256="a"*64, clientSha256="b"*64, profileSha256="c"*64,
                    lanes=[dict(row=0, startX=1, endX=20, z=2, captureSha256=digest,
                                **survey.lane_metrics(frames, 60))])
        report = folder / "survey.json"
        report.write_text(json.dumps(data))
        return report

    def cli(self, expected, *args):
        process = subprocess.run([sys.executable, "-I", "-B", ROOT / "tools/pulse/baseline.py", *args],
                                 stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
        self.assertEqual(process.returncode, expected)
        self.assertNotIn(str(self.root), process.stdout + process.stderr)
        return json.loads(process.stdout)

    def test_explicit_approval_and_ci(self):
        review = self.cli(0, *self.paths)
        self.assertEqual(review["status"], "review")
        self.assertEqual(review["surveySha256"], self.hashes)
        self.cli(2, *self.paths, "--out", self.out)
        self.cli(2, *self.paths, "--out", self.out, "--approve", *reversed(self.hashes))
        self.assertFalse(self.out.exists())
        marker = self.cli(0, *self.paths, "--out", self.out, "--approve", *self.hashes)
        self.assertEqual(marker["status"], "approved")
        self.assertEqual(self.cli(0, "--verify", self.out), marker)
        self.cli(2, *self.paths, "--out", self.out, "--approve", *self.hashes)
        self.assertEqual((self.out / "survey.json").read_bytes(), self.paths[0].read_bytes())
        current = self.flight("c", 9, peak=25)
        repeat = self.flight("d", 9, peak=27)
        args = ["--verify", self.out, "--candidate", current, "--repeat"]
        self.cli(2, *args, current)
        result = self.cli(1, *args, repeat)
        self.assertEqual(result["spikes"][0]["classification"], "repeated")
        self.assertEqual(self.cli(0, *args, self.flight("e", 9.2))["status"], "pass")
        self.assertEqual(self.cli(0, "--verify", self.out), marker)
        with (self.out / "repeat.json").open("a") as file:
            file.write(" ")
        self.cli(2, "--verify", self.out)

    def test_reject_drift_reuse_or_corruption(self):
        with self.assertRaises(ValueError):
            baseline.prepare([self.paths[0], self.paths[0]])
        for i, other in enumerate([self.flight("changed", 12), self.flight("peak", 9, 20)]):
            report = baseline.prepare([self.paths[i], other], self.out, self.hashes)
            self.assertEqual(report["status"], "unstable")
            self.assertFalse(self.out.exists())
        path = self.paths[0]
        original = json.loads(path.read_text())
        for edit in [dict(clientSha256="f"*64), dict(profileSha256="d"*64), dict(file="ignored")]:
            path.write_text(json.dumps({**original, **edit}))
            with self.assertRaises(ValueError):
                baseline.prepare(self.paths)
        original["lanes"][0]["memoryPeak"] = {"rssBytes": 2048}
        path.write_text(json.dumps(original))
        with self.assertRaises(ValueError):
            baseline.prepare(self.paths)

    def test_isolated_reference(self):
        for i, path in enumerate(self.paths):
            data = json.loads(path.read_text())
            data["gpuMode"] = "isolated"
            path.write_text(json.dumps(data))
            if i == 0:
                with self.assertRaises(ValueError):
                    baseline.prepare(self.paths)
        result = baseline.prepare(self.paths)
        self.assertEqual(result["status"], "review")

    def test_input_changed_after_review(self):
        original_review = baseline.review

        def change(documents):
            self.paths[0].write_text("{}")
            return original_review(documents)

        with patch("baseline.review", side_effect=change), self.assertRaises(ValueError):
            baseline.prepare(self.paths, self.out, self.hashes)
        self.assertFalse(self.out.exists())

    def test_capture_changed_after_review(self):
        original_review = baseline.review

        def change(documents):
            (self.paths[1].parent / "lane-00.jsonl").write_text("{}")
            return original_review(documents)

        with patch("baseline.review", side_effect=change), self.assertRaises(ValueError):
            baseline.prepare(self.paths, self.out, self.hashes)
        self.assertFalse(self.out.exists())

    def test_incomplete_or_symlink(self):
        self.out.mkdir()
        (self.out / "survey.json").write_bytes(self.paths[0].read_bytes())
        with self.assertRaises(ValueError):
            baseline.verify(self.out)
        link = self.root / "link"
        try:
            link.symlink_to(self.paths[0])
        except OSError:
            self.skipTest("symlink permission unavailable")
        with self.assertRaises(ValueError):
            baseline.prepare([link, self.paths[1]])

    def test_workflow_read_only(self):
        workflow = (ROOT / ".github/workflows/perf-regress.yml").read_text()
        job = workflow.split("\n  pulse:\n")[1]
        self.assertIn("contents: read", workflow)
        self.assertNotIn("contents: write", workflow)
        for text in ("persist-credentials: false", "vars.AIVERSE_MAC_RUNNER == '1'",
                     "vars.AIVERSE_PULSE_REGRESSION == '1'", "github.event_name == 'workflow_dispatch'",
                     "github.ref == 'refs/heads/codex/pulse-5-investigations'", "for run in current repeat",
                     'baseline.py --verify "$baseline"', '--repeat "$out/repeat/survey.json"'):
            self.assertIn(text, job)
        self.assertNotIn("--approve", job)
        self.assertNotIn("update_baseline", job)


if __name__ == "__main__":
    unittest.main()
