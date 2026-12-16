#!/usr/bin/env python3
"""Exercise the Android measurement protocol without a connected device."""
import contextlib
import io
import json
from pathlib import Path
import sys
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools" / "perf"))
import a05s_fps30 as probe


def window(fps=40, p99=28, backend="gles", t=None):
    stamp = "" if t is None else f"{1700000000+t}.000 "
    return (stamp + f"[perf] window backend={backend} frames={5 * fps} fps={fps:.1f} "
            f"wall_ms avg={1000/fps:.2f} p50=25.00 p95=26.00 p99={p99:.2f} max=50.00")


class Scoring(unittest.TestCase):
    def measure(self, *rows):
        steady, _, _ = probe.parse([window(10, 500)] * 2 + list(rows), "gles")
        return probe.score(steady)

    def test_warmup_and_boundary(self):
        result = self.measure(window(30, 100), window(60), "[perf] summary")
        self.assertEqual(result["fps30"], "pass")
        self.assertEqual(result["mean_fps"], 45)
        self.assertEqual(result["min_5s_fps"], 30)
        self.assertEqual(result["worst_p99_ms"], 100)
        self.assertEqual(len(result["windows"]), 2)

    def test_minimum_and_stalls(self):
        self.assertEqual(self.measure(window())["fps30"], "insufficient")
        self.assertEqual(self.measure(window(29), window(60))["fps30"], "fail")
        self.assertEqual(self.measure(window(60, 100.01), window())["fps30"], "fail")

    def test_late_first_frame(self):
        lines = ["1700000008.000 [loading] first map frame in 8000.0 ms"]
        steady, first, _ = probe.parse(lines + [window(t=t) for t in (5, 10, 15, 20, 25)], "gles")
        self.assertEqual(first, 8000)
        self.assertEqual(len(steady), 2)
        with self.assertRaises(probe.ProbeError):
            probe.parse(lines * 2, "gles")

    def test_mixed_invalid_and_short(self):
        for bad in (window(backend="vulkan"), window().replace("frames=200", "frames=180"),
                    window().replace("fps=40.0", "fps=60.0"), "[perf] window bad"):
            with self.subTest(bad=bad), self.assertRaises(probe.ProbeError):
                self.measure(window(), bad)

    def test_installed_reference(self):
        path = ROOT / "docs" / "evidence" / "a05s-fps30-baseline.json"
        records = json.loads(path.read_text(encoding="utf-8"))["measurements"]
        self.assertTrue({"gles", "vulkan"}.issubset({r["api"] for r in records}))
        self.assertTrue({"pass", "fail"}.issubset({r["fps30"] for r in records}))
        for result in records:
            self.assertIn(result["scene"], probe.PACKAGES)
            self.assertIn(result["api"], ("gles", "vulkan"))
            self.assertEqual(len(result["windows"]), 5)
            for key, value in probe.score(result["windows"]).items():
                self.assertEqual(result[key], value)

    def test_sphere_diagnostics(self):
        path = ROOT / "docs" / "evidence" / "a05s-fps30-stage6-device.json"
        records = json.loads(path.read_text(encoding="utf-8"))["measurements"]
        self.assertEqual(len(records), 9)
        for result in records:
            self.assertEqual(result["source"], "installed")
            self.assertEqual(result["updated"], "2026-11-22")
            self.assertTrue(result["comparison_only"])
            self.assertEqual(len(result["windows"]), 5)
            if result["strata_log"]:
                self.assertEqual(result["strata"]["instances"], 20)
                self.assertEqual(result["strata"]["failures"], 0)
                self.assertEqual(result["strata"]["enabled"], 1)
            for key, value in probe.score(result["windows"]).items():
                self.assertEqual(result[key], value)

    def test_current_engine_and_cook_replay(self):
        path = ROOT / "docs" / "evidence" / "a05s-fps30-stage7-device.json"
        records = json.loads(path.read_text(encoding="utf-8"))["measurements"]
        defaults = {(r["scene"], r["api"]) for r in records
                    if r["source"] == "candidate" and not r["comparison_only"]}
        self.assertEqual(defaults, {(scene, api) for scene in probe.PACKAGES for api in ("gles", "vulkan")})
        self.assertEqual({r["api"] for r in records if r["source"] == "recooked" and not r["comparison_only"]},
                         {"gles", "vulkan"})
        stale, fresh = [], []
        for result in records:
            self.assertEqual(result["installed_version"], "0.1.0.6")
            self.assertEqual(result["version_code"], 60001)
            self.assertGreaterEqual(len(result["windows"]), 2)
            expected = probe.score(result["windows"])
            if result["strata_log"]:
                stats = result["strata"]
                if not probe.verified_geometry(stats):
                    expected["fps30"] = "unverified_strata"
                if result["scene"] == "spheres":
                    self.assertEqual(stats["instances"], 20)
                    (stale if result["source"] == "candidate" else fresh).append(stats)
            for key, value in expected.items():
                self.assertEqual(result[key], value)
        self.assertTrue(stale and fresh)
        for stats in stale:
            self.assertEqual((stats["cookStale"], stats["cooked"], stats["strataTris/frame"]), (4, 0, 0))
            self.assertEqual(stats["autoLod"], 4)
        for stats in fresh:
            self.assertEqual((stats["cookStale"], stats["cooked"]), (0, 4))
            self.assertTrue(probe.verified_geometry(stats))

    def test_results_screen_device_regression(self):
        path = ROOT / "docs" / "evidence" / "a05s-fps30-stage8-device.json"
        records = json.loads(path.read_text(encoding="utf-8"))["measurements"]
        before, = [r for r in records if r["build"] == "diagnostic"]
        frames = before["state_samples"]
        self.assertEqual(frames[0][:3], [1, 0, 0])
        self.assertEqual(frames[1][:3], [2, 1, 2])
        self.assertGreaterEqual(frames[-1][0], 300)
        self.assertTrue(all(f[1:] == [1, 2, 0, 2, 0, 0, 0] for f in frames[1:]))
        self.assertEqual(probe.results_step(before), "fail")
        after, = [r for r in records if r.get("results_step")]
        self.assertEqual(probe.results_step(after), "pass")
        self.assertEqual(after["results_step"], "pass")
        self.assertEqual(before["strata"]["instances"], after["strata"]["instances"])
        self.assertEqual(after["strata"]["cooked"], 4)
        self.assertGreater(after["strata"]["shadowModelTris/frame"], 0)
        self.assertLess(after["render"][0], before["render"][0])
        self.assertEqual({r["api"] for r in records if not r["comparison_only"]}, {"gles", "vulkan"})
        for result in records:
            for key, value in probe.score(result["windows"]).items():
                self.assertEqual(result[key], value)

    def test_strata_budget_device_replay(self):
        path = ROOT / "docs" / "evidence" / "a05s-fps30-stage9-device.json"
        records = json.loads(path.read_text(encoding="utf-8"))["measurements"]
        ordinary = {(r["api"], r.get("extended", False)) for r in records if not r["comparison_only"]}
        self.assertEqual(ordinary, {(api, extended) for api in ("gles", "vulkan") for extended in (False, True)})
        explicit = {r["triangle_budget"] for r in records if r["triangle_budget"] is not None}
        self.assertTrue({0, 100000}.issubset(explicit))
        automatic = set()
        for result in records:
            for key, value in probe.score(result["windows"]).items():
                self.assertEqual(result[key], value)
            if result.get("extended"):
                self.assertGreaterEqual(len(result["windows"]), 16)
                self.assertFalse(result["comparison_only"])
            if result["strata_log"]:
                stats = result["strata"]
                self.assertTrue(probe.verified_geometry(stats))
                self.assertEqual((stats["instances"], stats["cooked"], stats["draws/frame"]), (20, 4, 20))
                self.assertGreater(stats["shadowModelTris/frame"], 0)
                if result["triangle_budget"] is not None:
                    self.assertEqual(stats["triangleTarget"], result["triangle_budget"])
                else:
                    automatic.add(result["api"])
                    self.assertEqual(probe.results_step(result), "pass")
                    self.assertEqual(stats["triangleTarget"], 128000)
                    self.assertGreater(stats["errorScale"], 1)
        self.assertEqual(automatic, {"gles", "vulkan"})

    def test_no_log_text_in_output(self):
        for row, expected in ((window(), 0), ("[perf] window SECRET", 2)):
            log = "\n".join(["SECRET", row] * 4)
            buf = io.StringIO()
            with patch.object(sys, "argv", ["probe", "--stdin", "--api", "gles"]), \
                    patch.object(sys, "stdin", io.StringIO(log)), patch.object(probe.signal, "signal"), \
                    contextlib.redirect_stdout(buf):
                self.assertEqual(probe.main(), expected)
            self.assertNotIn("SECRET", buf.getvalue())
            json.loads(buf.getvalue())


class Device(unittest.TestCase):
    def setUp(self):
        self.props = dict.fromkeys(probe.KEYS, "")
        self.launches = []
        self.running = ""
        self.log = "\n".join(["[loading] first map frame in 743.1 ms",
                              "[gfx] screen 2400x1080, render 1200x540"] + [window()] * 7)
        for obj, name, fn in ((probe, "shell", self.shell), (probe, "condition", self.condition),
                              (probe.time, "sleep", lambda _: None)):
            mock = patch.object(obj, name, fn)
            mock.start()
            self.addCleanup(mock.stop)

    def shell(self, *args, **kwargs):
        if args == ("getprop", "ro.product.model"):
            return "SM-A057F"
        if args[0] == "getprop":
            return self.props[args[1]]
        if args[0] == "setprop":
            self.assertIn(args[1], probe.KEYS)
            self.props[args[1]] = args[2]
            return ""
        if args[0] == "pidof":
            return self.running
        pkg = getattr(self, "expected_package", probe.PACKAGES["castle"])
        target = pkg + "/.Activity"
        if args == ("cmd", "package", "resolve-activity", "--brief", pkg):
            return target
        if args == ("date", "+%s"):
            return "1700000000"
        if args == ("am", "start", "-W", "-n", target):
            self.assertEqual(self.props[probe.KEYS[1]], "AIVERSE_PERF_LOG=5")
            self.on_launch = dict(self.props)
            self.launches.append("start")
            self.running = "42"
            return "Status: ok"
        if args == ("am", "force-stop", pkg):
            self.assertEqual(self.running, "42")
            self.launches.append("stop")
            self.running = ""
            return ""
        self.fail("unexpected Android command")

    def condition(self, command):
        if command.startswith("dumpsys power "):
            return "mWakefulness=Awake"
        if command.startswith("dumpsys window policy "):
            return "showing=false"
        if command.startswith("dumpsys package "):
            return "versionCode=1\nversionName=0.1.0\nlastUpdateTime=2026-12-06"
        self.assertTrue(command.startswith(
            "logcat -b main -d -v epoch -T 1700000000.000 --pid=42 -s AIVERSE:I | grep "))
        if isinstance(self.log, BaseException):
            raise self.log
        return self.log

    def test_measure_and_restore(self):
        row = probe.sample("castle", "gles")
        self.assertEqual(row["fps30"], "pass")
        self.assertEqual(row["render"], [1200, 540])
        self.assertEqual(row["first_map_ms"], 743.1)
        self.assertEqual(len(row["windows"]), 5)
        self.assertEqual(self.launches, ["start", "stop"])
        self.assertFalse(any(self.props.values()))

    def test_no_map_no_pass(self):
        self.log = "\n".join([window()] * 7)
        self.assertEqual(probe.sample("castle", "gles")["fps30"], "unverified_map")

    def test_do_not_take_over(self):
        self.props[probe.KEYS[-1]] = "occupied"
        with self.assertRaises(probe.ProbeError):
            probe.sample("castle", "gles")
        self.assertEqual(self.props[probe.KEYS[-1]], "occupied")
        self.props[probe.KEYS[-1]] = ""
        self.running = "13"
        with self.assertRaises(probe.ProbeError):
            probe.sample("castle", "gles")
        self.assertEqual(self.running, "13")
        self.assertFalse(self.launches)

    def test_triangle_budget(self):
        for budget in (0, 250000):
            result = probe.sample("castle", "gles", triangle_budget=budget)
            self.assertIn("AIVERSE_STRATA_TRI_BUDGET=" + str(budget), self.on_launch.values())
            self.assertEqual(result["triangle_budget"], budget)
            self.assertFalse(any(self.props.values()))
        for budget in (-1, 100000001, "unsafe"):
            with self.assertRaises(probe.ProbeError):
                probe.sample("castle", "gles", triangle_budget=budget)
        with self.assertRaises(probe.ProbeError):
            probe.sample("skirmish", "gles", triangle_budget=0)

    def test_diagnostics_are_comparisons(self):
        for kind, prop in (("geometry-only", "AIVERSE_GEOMETRY_ONLY=1"),
                           ("shadows-off", "AIVERSE_SHADOWS=off"),
                           ("render-360", "AIVERSE_RENDER_SCALE=0.333333")):
            result = probe.sample("castle", "gles", diagnostic=kind)
            self.assertIn(prop, self.on_launch.values())
            self.assertEqual(result["diagnostic"], kind)
            self.assertTrue(result["comparison_only"])
            self.assertFalse(any(self.props.values()))
        with self.assertRaises(probe.ProbeError):
            probe.sample("castle", "gles", diagnostic="other")

    def test_candidate_rejects_unknown_build(self):
        with self.assertRaises(probe.ProbeError):
            probe.sample("castle", "gles", candidate=True)
        self.assertFalse(self.launches)
        self.assertFalse(set(probe.PACKAGES.values()) & set(probe.CANDIDATES.values()))

    def test_candidate_uses_isolated_identity(self):
        self.expected_package = probe.CANDIDATES["castle"]
        with patch.object(probe, "metadata", return_value={"installed_version": "0.1.0.6", "version_code": 60001}):
            measured = probe.sample("castle", "gles", candidate=True)
        self.assertEqual(measured["source"], "candidate")
        self.assertFalse(measured["comparison_only"])
        self.assertFalse(any(self.props.values()))

    def test_strata_trace_is_numeric_only(self):
        self.assertEqual(probe.sample("castle", "gles", True)["fps30"], "unverified_strata")
        self.log += ("\n[strata] enabled=1 instances=20 strataTris/frame=278000 errorScale=3.10"
                     " failures=0 cooked=4 cookStale=0 fallbacks/frame=0.00 SECRET")
        measured = probe.sample("castle", "gles", True)
        self.assertEqual(measured["strata"]["strataTris/frame"], 278000)
        self.assertEqual(measured["fps30"], "pass")
        self.assertNotIn("SECRET", json.dumps(measured))

    def test_reject_stale_or_partial_geometry(self):
        for counters in ("cookStale=1 cooked=3 fallbacks/frame=0.00", "cookStale=0 cooked=0 fallbacks/frame=0.00",
                         "cookStale=0 cooked=4 fallbacks/frame=0.01", "cooked=4", ""):
            with self.subTest(counters=counters):
                log = self.log + ("\n[strata] enabled=1 instances=20 strataTris/frame=85100 failures=0 "
                                  "staged=3 autoLod=1 autoStrata=3 portableSources=3 ") + counters
                with patch.object(self, "log", log):
                    result = probe.sample("castle", "gles", True)
                self.assertEqual(result["strata"]["autoLod"], 1)
                self.assertEqual(result["fps30"], "unverified_strata")
                self.assertFalse(any(self.props.values()))

    def test_only_bounded_governor_transitions(self):
        self.log += ("\n[quality] down: shadows 1 lights 2 materials 0 resolution 0.667"
                     " (window 57.4 ms, best 23.2 ms, previous step +10%) SECRET"
                     "\n[quality] down: shadows 100 SECRET")
        result = probe.sample("castle", "gles", True)
        self.assertEqual(result["quality_steps"], [dict(direction="down", shadows=1, lights=2,
                                                        materials=0, scale=0.667, window_ms=57.4)])
        self.assertNotIn("SECRET", json.dumps(result))
        self.assertFalse(any(self.props.values()))

    def test_results_step_needs_real_postmatch_feedback(self):
        message = ("[quality] down: shadows 1 lights 2 materials 0 resolution 0.667"
                   " (window 57.4 ms, best 23.2 ms, previous step +10%) screen=results")
        stats = dict(enabled=1, instances=20, failures=0, cooked=4, cookStale=0,
                     **{"strataTris/frame": 740000, "fallbacks/frame": 0})
        base = dict(first_map_ms=4000, windows=[[100, 20, 50, 95]] * 2, strata=stats)
        self.assertEqual(probe.results_step(base), "fail")
        for log in (message.replace("results", "playing"), message.replace("results", "resultsSecret"),
                    message.replace("down", "up"), message.replace("57.4", "0.0")):
            steps = probe.quality_steps([log])
            self.assertNotIn("Secret", json.dumps(steps))
            self.assertEqual(probe.results_step(dict(base, quality_steps=steps)), "fail")
        measured = dict(base, quality_steps=probe.quality_steps([message]))
        self.assertEqual(probe.results_step(measured), "pass")
        self.assertEqual(probe.results_step(dict(measured, first_map_ms=None)), "unverified")
        self.assertEqual(probe.results_step(dict(measured, strata=dict(stats, cookStale=1))), "unverified")
        self.assertEqual(probe.results_step(dict(measured, windows=[])), "unverified")

    def test_live_results_gate_keeps_fps_independent(self):
        self.expected_package = probe.RECOOKED["spheres"]
        self.log += ("\n[strata] enabled=1 instances=20 strataTris/frame=278000"
                     " failures=0 cooked=4 cookStale=0 fallbacks/frame=0.00")
        args = ["probe", "--scene", "spheres", "--recooked", "--api", "gles", "--require-results-step"]
        for expected, rc in (("fail", 1), ("pass", 0)):
            out = io.StringIO()
            with patch.object(sys, "argv", args), patch.object(probe.signal, "signal"), \
                    patch.object(probe, "metadata", return_value={"installed_version": "0.1.0.6",
                                                                 "version_code": 60001}), \
                    contextlib.redirect_stdout(out):
                self.assertEqual(probe.main(), rc)
            record = json.loads(out.getvalue())
            self.assertEqual(record["results_step"], expected)
            self.assertTrue(record["comparison_only"])
            self.assertEqual(record["fps30"], "pass")
            self.assertFalse(any(self.props.values()))
            self.log += ("\n[quality] down: shadows 1 lights 2 materials 0 resolution 0.667"
                         " (window 57.4 ms, best 23.2 ms, previous step +10%) screen=results")

    def test_extended_excludes_overrides_and_early_stops(self):
        self.expected_package = probe.RECOOKED["spheres"]
        for kwargs in ({"triangle_budget": 0}, {"strata_log": True}, {"diagnostic": "shadows-off"}):
            with self.assertRaises(probe.ProbeError):
                probe.sample("spheres", "gles", recooked=True, extended=True, **kwargs)
        short = self.log + "\n[perf] summary"
        long = self.log + "\n" + "\n".join([window()] * 11)
        for log, expected in ((short, "insufficient"), (long, "pass")):
            with patch.object(probe, "metadata", return_value={"installed_version": "0.1.0.6",
                                                               "version_code": 60001}), patch.object(self, "log", log):
                measured = probe.sample("spheres", "gles", recooked=True, extended=True)
            self.assertEqual(measured["fps30"], expected)
            self.assertIn("AIVERSE_EXIT_AFTER_FRAMES=10000", self.on_launch.values())
            self.assertFalse(measured["comparison_only"])
            self.assertTrue(measured["extended"])
            self.assertFalse(any(self.props.values()))

    def test_extended_rejects_stdin(self):
        with patch.object(sys, "argv", ["probe", "--stdin", "--api", "gles", "--extended"]), \
                contextlib.redirect_stderr(io.StringIO()), self.assertRaises(SystemExit) as stopped:
            probe.main()
        self.assertEqual(stopped.exception.code, 2)
        self.assertFalse(self.launches)

    def test_slow_fallback_waits_for_real_counters(self):
        short = "\n".join(["[loading] first map frame in 3500.0 ms"] + [window(3, 380)] * 7)
        long = short + ("\n" + window(3, 380)) * 14
        full = long + ("\n[strata] enabled=1 instances=20 staged=0 autoLod=4 autoStrata=0"
                       " failures=0 strataTris/frame=0 cooked=0 cookStale=4 fallbacks/frame=0.00"
                       " cameraModelTris/frame=8990200 shadowModelTris/frame=12982504")
        self.assertFalse(probe.complete_trace(short.splitlines()))
        self.assertTrue(probe.complete_trace(full.splitlines()))
        self.assertTrue(probe.complete_trace([window(3)] * 24))
        outputs = iter([short, long, full])

        def gradual(command):
            return next(outputs) if command.startswith("logcat ") else self.condition(command)
        with patch.object(probe, "condition", gradual):
            result = probe.sample("castle", "gles", True)
        self.assertEqual(result["strata"]["cookStale"], 4)
        self.assertEqual(result["strata"]["cameraModelTris/frame"], 8990200)
        self.assertEqual(result["fps30"], "unverified_strata")
        self.assertEqual(len(result["windows"]), 19)
        self.assertFalse(any(self.props.values()))

    def test_recooked_uses_separate_sphere_package(self):
        self.expected_package = probe.RECOOKED["spheres"]
        self.assertNotIn(self.expected_package, (*probe.PACKAGES.values(), *probe.CANDIDATES.values()))
        with patch.object(probe, "metadata", return_value={"installed_version": "0.1.0.6", "version_code": 60001}):
            row = probe.sample("spheres", "gles", recooked=True)
        self.assertEqual(row["source"], "recooked")
        self.assertFalse(row["comparison_only"])
        self.assertFalse(any(self.props.values()))
        for scene, candidate in (("skirmish", False), ("castle", False), ("spheres", True)):
            with self.assertRaises(probe.ProbeError):
                probe.sample(scene, "gles", candidate=candidate, recooked=True)

    def test_locked_or_unknown_display(self):
        with patch.object(probe, "condition", side_effect=["mWakefulness=Awake", "showing=true"]):
            with self.assertRaises(probe.ProbeError):
                probe.sample("castle", "gles")
        self.assertFalse(any(self.props.values()))
        self.assertFalse(self.launches)

    def test_partial_property_failure(self):
        def fail_second(*args):
            if args[:2] == ("setprop", probe.KEYS[1]) and args[2]:
                raise probe.ProbeError("write rejected")
            return self.shell(*args)
        with patch.object(probe, "shell", fail_second), self.assertRaises(probe.ProbeError):
            with probe.temporary(["first", "second"]):
                self.fail("unexpected launch")
        self.assertFalse(any(self.props.values()))

    def test_cleanup_if_interrupted(self):
        self.log = KeyboardInterrupt()
        with self.assertRaises(KeyboardInterrupt):
            probe.sample("castle", "gles")
        self.assertEqual(self.launches, ["start", "stop"])
        self.assertFalse(any(self.props.values()))


if __name__ == "__main__":
    unittest.main()
