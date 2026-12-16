import os
import itertools
import json
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parent))
import curve
import study


class Study(unittest.TestCase):
    def test_selected_server_report(self):
        scope = dict(gameId="game", plan="32", experimentId="trial")
        row = dict(players=50,firstLosses=12,level=1,arm="A")
        valid = dict(scope, rows=[row], capturedAt=100000, schema=1)
        with tempfile.TemporaryDirectory() as root, patch("study.time.time",return_value=100000):
            path = Path(root) / "study.json"
            with patch.dict(os.environ, AIVERSE_DIFFICULTY_REPORT=str(path)):
                path.write_text(json.dumps(valid))
                self.assertEqual(study.server_snapshot(scope),([row],100000))
                for bad in (dict(capturedAt=True),dict(capturedAt=100061),dict(capturedAt=13599),
                            dict(schema=True),dict(rows=[]),dict(plan="33"),dict(unexpected="secret")):
                    path.write_text(json.dumps(dict(valid,**bad)))
                    with self.assertRaises(ValueError):
                        study.server_snapshot(scope)
                for data in (b"{}",b"{",b" " * 524289,b'{"schema":1,"schema":1}',b"\xff"):
                    path.write_bytes(data)
                    with self.assertRaises(ValueError) as err:
                        study.server_snapshot(scope)
                    self.assertNotIn(str(path), str(err.exception))
                if os.name == "posix":
                    target = Path(root) / "other.json"
                    target.write_text(json.dumps(valid))
                    path.unlink()
                    path.symlink_to(target)
                    with self.assertRaises(ValueError):
                        study.server_snapshot(scope)

    def test_resource_distribution(self):
        cfg = dict(players=100, maxAttempts=2, retryPercent=100, initial=2, cost=1, reward=0)
        data = study.forecast([dict(target=[.4, .6])]*2, cfg, "target", [], "")
        first, last = data["levels"]
        self.assertEqual((first["completed"], first["exited"], first["retries"]), (75, 25, 50))
        self.assertEqual((last["entered"], last["completed"], last["blocked"]), (75, 25, 50))
        self.assertEqual(data["totals"]["deficit"], 50)
        self.assertEqual(data["totals"]["secondsPerPlayer"], 180)

    def test_mass(self):
        for loss in (0, .15, .95, 1):
            for cost in (0, 1, 4):
                result = study.forecast([dict(target=[loss, loss])]*20, dict(cost=cost), "target", [], "")
                t = result["totals"]
                self.assertAlmostEqual(t["exited"]+t["blocked"]+t["completed"], 1000)
                for row in result["levels"]:
                    self.assertAlmostEqual(row["completed"]+row["exited"]+row["blocked"], row["entered"])
        self.assertEqual(len(study.forecast([dict(target=[0,0])]*1024, {}, "target", [], "")["levels"]), 1024)

    def test_proportions(self):
        levels = [dict(target=[.4,.6])]
        sample = dict(level=1, arm="A", players=100, firstLosses=90)
        for losses, signal in [(0,"harden"),(38,"hold"),(50,"hold"),(90,"ease")]:
            stats = study.summarize([dict(sample, firstLosses=losses)], levels, "")
            self.assertEqual(stats[1, "A"]["signal"], signal)
        for bad in ([sample]*2, [dict(sample, player="private")], [dict(sample, arm="B")],
                    [dict(sample, firstLosses=True)], [dict(sample, players=80)], [dict(sample, level=2)]):
            with self.assertRaises(ValueError):
                study.summarize(bad, levels, "")
        small = [dict(sample, players=29, firstLosses=29)]
        self.assertEqual(study.summarize(small, levels, "")[1,"A"]["signal"], "insufficient")
        for rows in (small, []):
            with self.assertRaises(ValueError):
                study.forecast(levels, {}, "A", rows, "")
        for bad in (dict(cost=-1), dict(cost=True), dict(maxAttempts=21), dict(extra=0), dict(retryPercent=101)):
            with self.assertRaises(ValueError):
                study.settings(bad)


def inputs():
    return dict(presets=[dict(id=str(n), losses=n, matches=10) for n in (1, 4, 9)],
                curve=[[1, .1], [3, .9], [4, .4]])


class Curve(unittest.TestCase):
    def test_cohorts(self):
        spec = inputs()
        spec.update(profile="novice", maxStep=1, cohorts=[
            {"profile": "expert", "from": 2,
             "presets": [dict(p, losses=10-p["losses"]) for p in spec["presets"]]}])
        levels = curve.fit(spec)["levels"]
        assert [x["profile"] for x in levels] == ["novice", "expert", "expert", "expert"]
        assert levels[2]["preset"] == "1" and levels[2]["lossRate"] == .9
        spec["maxStep"] = 0
        self.assertEqual(len({x["preset"] for x in curve.fit(spec)["levels"]}), 1)
        for start in [1, 5, True]:
            spec["cohorts"][0]["from"] = start
            with self.assertRaises(ValueError):
                curve.fit(spec)
        spec["cohorts"][0]["from"] = 2
        spec["cohorts"][0]["presets"].reverse()
        with self.assertRaises(ValueError):
            curve.fit(spec)

    def test_stage_hero_levels(self):
        spec = inputs()
        spec.update(profile="average", heroLevel=1, cohorts=[
            {"from": 3, "profile": "average", "heroLevel": 3, "presets": spec["presets"]}])
        self.assertEqual([r["heroLevel"] for r in curve.fit(spec)["levels"]], [1, 1, 3, 3])
        for bad in (0, True, 256, "3", None):
            with self.assertRaises(ValueError):
                curve.fit(dict(spec, heroLevel=bad))
            with self.assertRaises(ValueError):
                curve.fit(dict(spec, cohorts=[dict(spec["cohorts"][0], heroLevel=bad)]))
        with self.assertRaises(ValueError):
            curve.fit(dict(inputs(), heroLevel=1))

    def test_example(self):
        path = Path(__file__).resolve().parents[2] / "examples/libraries/app/difficulty.json"
        result = curve.fit(json.loads(path.read_text()))
        self.assertEqual(len(result["levels"]), 7)
        self.assertEqual(result["levels"][4]["preset"], "standard")
        self.assertFalse(result["allInRange"])

    def test_calibration_import(self):
        spec = inputs()
        spec["presets"][0].update(losses=5, starts=[dict(matches=5, losses=n) for n in (0, 5)])
        result = curve.fit(spec)
        self.assertIn("oppositeStartOutcomes", result["warnings"])
        self.assertEqual(result["samples"], spec["presets"])
        spec["presets"][0]["losses"] = 4
        with self.assertRaisesRegex(ValueError, "mirrored"):
            curve.fit(spec)

    def test_control_points(self):
        spec = inputs()
        self.assertEqual(curve.targets(spec), [[.1, .1], [.5, .5], [.9, .9], [.4, .4]])
        result = curve.fit(spec)
        self.assertEqual([x["preset"] for x in result["levels"]], ["1", "4", "9", "4"])
        self.assertAlmostEqual(result["levels"][1]["deviation"], -.1)

    def test_global_optimum(self):
        spec = inputs()
        del spec["curve"]
        spec.update(rules=[[.1, .1], [.85, 1], [.8, 1]], maxStep=1)
        result = curve.fit(spec)
        self.assertEqual([x["preset"] for x in result["levels"]], ["4", "9", "9"])
        for step in range(3):
            spec["maxStep"] = step
            result = curve.fit(spec)
            def score(seq):
                return sum(max(lo-rate, rate-hi, 0)**2 for (lo, hi), rate in zip(spec["rules"], seq))
            rates = [.1, .4, .9]
            best = min(score([rates[i] for i in seq]) for seq in itertools.product(range(3), repeat=3)
                       if all(abs(a-b) <= step for a, b in zip(seq, seq[1:])))
            self.assertAlmostEqual(sum(x["deviation"]**2 for x in result["levels"]), best)

    def test_uninformative(self):
        spec = inputs()
        for p in spec["presets"]:
            p.update(losses=5)
        result = curve.fit(spec)
        self.assertEqual(result["warnings"], ["identicalLossRates"])
        self.assertTrue(all(x["preset"] is None for x in result["levels"]))
        self.assertFalse(result["allInRange"])

    def test_heat_and_comparison(self):
        spec = dict(rules=[[.3,.4], [.45,.50], [.1,.2], [.5,.6]],
                    presets=[dict(id="p", losses=4, matches=10)])
        rows = curve.fit(spec)["levels"]
        self.assertEqual([r["heat"] for r in rows], ["target", "near", "hard", "easy"])
        self.assertEqual(rows[1]["matches"], 10)
        spec["presets"][0]["comparison"] = dict(losses=2, matches=10, heroLevel=3)
        row = curve.fit(spec)["levels"][0]
        self.assertEqual(row["heat"], "sensitive")
        self.assertAlmostEqual(row["comparisonDelta"], -.2)
        with self.assertRaises(ValueError):
            curve.fit(dict(spec, profile="novice", heroLevel=3))
        spec["presets"][0]["comparison"]["matches"] = 20
        with self.assertRaises(ValueError):
            curve.fit(spec)
        spec = inputs()
        spec["presets"][0]["comparison"] = dict(losses=1, matches=10, heroLevel=2)
        with self.assertRaises(ValueError):
            curve.fit(spec)
        spec = inputs()
        for p in spec["presets"]:
            p.update(losses=3, comparison=dict(losses=0, matches=10, heroLevel=2))
        self.assertTrue(all(r["heat"]=="unknown" for r in curve.fit(spec)["levels"]))

    def test_validate(self):
        for kwargs in ({"curve": []}, {"curve": [[2, .5]]}, {"curve": [[1, .2], [1, .3]]},
                       {"curve": [[1, True]]}, {"curve": [[1, float("nan")]]}, {"maxStep": -1},
                       {"rules": [[0, 1]]}, {"presets": [dict(id="a", losses=2, matches=1)]}):
            with self.subTest(kwargs=kwargs), self.assertRaises(ValueError):
                curve.fit(dict(inputs(), **kwargs))
        with self.assertRaises(ValueError):
            curve.fit(dict(presets=inputs()["presets"], rules=[[.8, .2]]))

    def test_mirrors(self):
        spec = dict(seeds=[1, 3], rules=[[.4, .6]], presets=[dict(id="p", starts=[
            dict(project="left", win="one", loss="two"), dict(project="right", win="two", loss="one")])])
        def fake(client, cases, out):
            self.assertEqual([c["seed"] for c in cases], [1, 3, 1, 3])
            return [dict(id=c["id"], status="finished", winner="two") for c in cases]
        with tempfile.TemporaryDirectory() as tmp:
            def fit(folder):
                return curve.fit(spec, client=Path(sys.executable), out=Path(tmp)/folder)
            with patch.object(curve.playlab, "run_cases", side_effect=fake):
                result = fit("ok")
                self.assertTrue(result["allInRange"])
                self.assertEqual(result["warnings"], ["oppositeStartOutcomes"])
                self.assertEqual([x["losses"] for x in result["samples"][0]["starts"]], [2, 0])
                with self.assertRaises(FileExistsError):
                    fit("ok")
            for status in ("time-limit", "error", "timeout", "draw", "finished"):
                rows = [dict(id=f"p0-s{s}-{seed}", status=status, winner="?") for s in range(2) for seed in (1, 3)]
                with patch.object(curve.playlab, "run_cases", return_value=rows), self.assertRaises(ValueError):
                    fit(status)
            spec["seeds"] = [1, 1]
            with self.assertRaises(ValueError):
                fit("duplicates")


if __name__ == "__main__":
    unittest.main()
