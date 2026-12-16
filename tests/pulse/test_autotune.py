"""Offline tuner checks using the existing native trace fixture."""
from pathlib import Path
import os
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parent))
import test_experiment
import autotune


class Quality(unittest.TestCase):
    def setUp(self):
        previous = Path.cwd()
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.addCleanup(os.chdir, previous)
        os.chdir(temp.name)
        fixture = test_experiment.Experiment()
        fixture.setUp()
        self.addCleanup(fixture.doCleanups)
        self.fixture = fixture
        self.args = fixture.opts
        self.args.memory_mib = None

    def test_select_and_protect(self):
        result = autotune.tune(self.args)
        self.assertEqual(self.fixture.order, ["high", "medium", "medium", "high"])
        self.assertEqual(result["recommendation"], {"AIVERSE_SHADOWS": "medium"})
        self.assertTrue(result["requiresVisualReview"])
        self.assertNotIn(str(self.fixture.root), (self.args.out / "tuning.json").read_text())
        with self.assertRaises(FileExistsError):
            autotune.tune(self.args)

    def test_visual_budget(self):
        self.args.setting, self.args.b = "textures", "medium"
        self.args.max_changed_ratio = .01
        result = autotune.tune(self.args)
        self.assertIsNone(result["recommendation"])
        self.assertEqual(result["trials"][0]["status"], "visualLimit")

    def test_lod_recommendation(self):
        self.args.setting, self.args.b = "lod", "medium"
        result = autotune.tune(self.args)
        self.assertEqual(result["recommendation"], {"AIVERSE_MODEL_LOD": "medium"})

    def test_keep(self):
        self.args.fps = 30
        result = autotune.tune(self.args)
        self.assertEqual(result["recommendation"], {"AIVERSE_SHADOWS": "high"})

    def test_sparse_memory(self):
        self.args.memory_mib = 1024
        with self.assertRaisesRegex(ValueError, "memory"):
            autotune.tune(self.args)
        self.assertFalse((self.args.out / "tuning.json").exists())

    def test_memory_sample_count(self):
        self.args.memory_mib = 1024
        for n in (1, 3):
            self.fixture.order.clear()
            self.args.out = self.fixture.root / f"case-{n}"
            with patch.object(autotune, "_memory", return_value={
                    "rssBytes": dict(samples=n, firstBytes=100, peakBytes=900)}):
                if n == 1:
                    with self.assertRaisesRegex(ValueError, "three"):
                        autotune.tune(self.args)
                else:
                    self.assertEqual(autotune.tune(self.args)["memoryMetric"], "rssBytes")

    def test_exhaust_and_match(self):
        self.args.fps = 144
        self.args.b = "low"
        run = autotune.experiment.run
        def compare(options):
            self.fixture.order.clear()
            return run(options)
        with patch.object(autotune.experiment, "run", side_effect=compare):
            result = autotune.tune(self.args)
        self.assertIsNone(result["recommendation"])
        self.assertEqual([x["level"] for x in result["trials"]], ["medium", "low"])

    def test_mismatch(self):
        self.fixture.alter = lambda row: row["ctx"].update(tick=999)
        with self.assertRaisesRegex(ValueError, "tick"):
            autotune.tune(self.args)

    def test_limits(self):
        def check(times, memory):
            return autotune.evaluate([dict(p95Ms=t, memoryBytes=m) for t, m in zip(times, memory)],
                                     dict(p95Ms=16, memoryBytes=100))[0]
        self.assertEqual(check([22, 14, 14, 22], [80, 110, 75, 80]), "unresolved")
        self.assertEqual(check([22, 14, 14, 15], [80]*4), "unresolved")
        self.assertEqual(check([17, 16, 16, 17], [80]*4), "unresolved")
        self.assertEqual(check([13]*4, [150, 90, 90, 150]), "candidate")


if __name__ == "__main__":
    unittest.main()
