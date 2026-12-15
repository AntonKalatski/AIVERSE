"""PULSE offline analysis: native and renderbench formats, grouping, gaps, CLI."""
import io
import json
import math
import subprocess
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))
from tools.pulse.analyze import analyze


def trace(*rows):
    return io.StringIO("".join(json.dumps(row) + "\n" for row in rows))


class AnalysisTests(unittest.TestCase):
    def test_thread_accounting_is_bounded_and_not_added_to_work(self):
        for cpu, expected in [(7, 18), (30, None)]:
            r = analyze(trace({"f": 1, "ms": 25, "s": {"platform.threadCpu": cpu}}))
            self.assertEqual(r["worst"].get("threadOffCpuMs"), expected)
            self.assertEqual(r["summary"]["peakMs"], 25)

    def test_map_binding_and_named_probes(self):
        ctx = {"region": "map.0", "eye": [6, 8, 9], "mapIdentity": "e"*16, "projectIdentity": "a"*16}
        rows = [{"f": i, "ms": ms, "ctx": dict(ctx), "s": {"sim": 5, "ecs.ai": 2, "platform.begin": 1}}
                for i, ms in enumerate((10, 28), 1)]
        rows[1]["ctx"]["eye"] = [7, 8, 9]
        r = analyze(trace(*rows), limit=1)
        self.assertEqual(r["mapIdentity"], "e"*16)
        self.assertEqual(r["projectIdentity"], "a"*16)
        self.assertEqual(r["mapRegion"], "map.0")
        self.assertEqual(r["hotspots"][0]["worstEye"], [7, 8, 9])
        self.assertEqual(r["worst"]["s"], {"sim": 5})
        self.assertEqual(r["worst"]["diagnostics"], {"ecs.ai": 2, "platform.begin": 1})
        for key in ("projectIdentity", "mapIdentity", "region"):
            prev = rows[0]["ctx"].pop(key)
            self.assertNotIn("mapIdentity", analyze(trace(*rows)))
            rows[0]["ctx"][key] = prev
        rows[0]["ctx"]["mapIdentity"] = "f"*16
        self.assertNotIn("mapIdentity", analyze(trace(*rows)))
        self.assertEqual(analyze(trace(*rows))["contrast"]["inBudgetPeers"], 0)
        rows[0]["ctx"]["mapIdentity"] = "not-a-digest"
        with self.assertRaises(ValueError):
            analyze(trace(*rows))


    def test_outside_body_keeps_missing_and_inconsistent_samples_unknown(self):
        rows = [{"f": i, "ms": ms, "ctx": {"region": "pier"}, **fields}
                for i, (ms, fields) in enumerate([(10, {"body": 4}), (9, {}), (8, {"body": 10}),
                                                  (24.64, {"body": 3.61})], 1)]
        report = analyze(trace(*rows))
        self.assertEqual(report["worst"]["outsideBodyMs"], 21.03)
        self.assertEqual(report["contrast"]["outsideBody"],
                         {"ms": 21.03, "samples": 1, "referenceP50Ms": 6, "deltaMs": 15.03})
        for i in [2, 3]:
            self.assertIsNone(analyze(trace(*rows), view="frame", frame=i)["frame"]["outsideBodyMs"])

    def test_native_shape_and_trigger(self):
        rows = [{"f": i, "serial": 0, "ms": ms, "body": 7, "t": i * .020,
                 "startup": False, "s": {"sim": 3, "sim/ai": 2},
                 "ctx": {"region": "river", "eye": [3, 5, 6], "yaw": 0, "tick": i,
                         "events": ["rain"] if i == 3 else []}}
                for i, ms in enumerate((10, 11, 45, 12), 1)]
        rows[2]["trigger"] = "threshold"
        source = trace(*rows)
        report = analyze(source, budget_ms=16)
        self.assertFalse(source.closed)
        self.assertEqual(report["summary"]["overBudget"], 1)
        self.assertEqual(report["summary"]["lostMs"], 29)
        self.assertEqual(report["summary"]["worstFrame"], 3)
        self.assertIsNone(report["summary"]["gpuP95Ms"])
        self.assertEqual(report["hotspots"][0]["region"], "river")
        self.assertEqual(report["situations"][0]["events"], ["rain"])
        self.assertEqual(report["worst"]["trigger"], "threshold")
        self.assertEqual(report["coverage"]["triggerFrames"], [3])
        self.assertEqual(report["worst"]["ctx"]["tick"], 3)

    def test_delayed_gpu_warmup_and_missing_samples(self):
        rows = [
            {"f": 10, "serial": 61, "ms": 900, "startup": True},
            {"gpu": 61, "ms": 300},
            {"gpu": 63, "ms": 6, "p": {"Water": 5, "Shadows": 1}},
            {"f": 11, "serial": 62, "ms": 34, "body": 9, "s": {"render": 7, "render/gi": 4}},
            {"f": 12, "serial": 63, "ms": 16},
            {"f": 13, "serial": 64, "ms": 17},
            {"gpu": 62, "ms": 20, "p": {"Water": 18, "Sky": 2}},
            {"gpu": 88, "ms": 600},
        ]
        report = analyze(trace(*rows))
        self.assertEqual(report["coverage"]["startupFrames"], 1)
        self.assertEqual(report["coverage"]["gpuOrphans"], 1)
        self.assertEqual(report["coverage"]["gpuMissing"], 1)
        self.assertEqual(report["summary"]["bodySamples"], 1)
        self.assertEqual(report["summary"]["gpuSamples"], 2)
        self.assertEqual(report["summary"]["gpuP95Ms"], 20)
        self.assertEqual(report["summary"]["peakMs"], 34)
        detail = analyze(trace(*rows), view="frame", frame=11, limit=1)["frame"]
        self.assertEqual(detail["s"], {"render": 7})
        self.assertEqual(detail["gpu"]["p"], {"Water": 18})
        self.assertEqual(detail["gpu"]["passCount"], 2)
        self.assertIsNone(analyze(trace(*rows), view="frame", frame=13)["frame"]["gpu"])
        with self.assertRaises(ValueError):
            analyze(trace(*rows), view="frame", frame=10)

    def test_incomplete_or_duplicate_serial_is_not_a_match(self):
        report = analyze(trace(
            {"f": 1, "ms": 35, "serial": 0}, {"gpu": 0, "ms": 20},
            {"f": 2, "ms": 20, "serial": 5}, {"gpu": 5, "ms": 8}, {"gpu": 5, "ms": 6},
            {"f": 3, "ms": 20, "serial": 7}, {"f": 4, "ms": 44, "serial": 7}, {"gpu": 7, "ms": 43},
        ))
        self.assertEqual(report["coverage"]["gpuMissing"], 4)
        self.assertEqual(report["coverage"]["gpuAmbiguous"], 3)
        self.assertIsNone(report["worst"]["gpu"])

    def test_spatial_cells_yaw_and_loss_priority(self):
        rows = [{"f": i, "ms": ms, "ctx": {"eye": [-.01, y, 16], "region": region, "yaw": yaw}}
                for i, (ms, y, yaw, region) in enumerate((
                    (32, 0, -0.01, "a"), (34, 0, 2 * math.pi - 0.01, "a"),
                    (42, 0, 0, "a"), (33, 17, -0.01, "a"), (21, 0, -0.01, "b")))]
        rows.extend([{"f": 5, "ms": 46}, {"f": 6, "ms": 16, "ctx": {"region": "a"}}])
        report = analyze(trace(*rows), budget_ms=16, view="hotspots", limit=2)
        self.assertNotIn("situations", report)
        self.assertEqual(report["coverage"]["locationGroups"], 5)
        self.assertEqual(report["coverage"]["positionedFrames"], 5)
        self.assertEqual(len(report["hotspots"]), 2)
        first, second = report["hotspots"]
        self.assertEqual(first["cell"], [-1, 0, 1])
        self.assertEqual(first["yawDeg"], 315)
        self.assertEqual(first["lostMs"], 34)
        self.assertEqual(first["worstFrame"], 1)
        self.assertEqual(second["yawDeg"], 0)
        self.assertEqual(second["peakMs"], 42)
        self.assertEqual(report["summary"]["overBudget"], 6)

    def test_event_combinations_are_order_independent(self):
        rows = [{"f": i, "ms": 30, "ctx": {"events": events}}
                for i, events in enumerate((["night", "rain", "rain"], ["rain", "night"], ["rain"], []))]
        result = analyze(trace(*rows), view="situations")
        self.assertNotIn("hotspots", result)
        self.assertEqual(result["coverage"]["eventFrames"], 3)
        groups = {tuple(group["events"]): group for group in result["situations"]}
        self.assertEqual(groups[("rain",)]["frames"], 3)
        self.assertEqual(groups[("night",)]["frames"], 2)
        self.assertEqual(groups[("night", "rain")]["frames"], 2)
        self.assertEqual(groups[("night", "rain")]["confidence"], "association")
        self.assertEqual(groups[("night", "rain")]["match"], "exact")

    def test_combination_first_when_single_event_conditions_are_fast(self):
        rows = [{"f": i, "ms": ms, "ctx": {"events": events}} for i, (events, ms) in enumerate((
            (["rain"], 8), (["night"], 10), (["rain", "night"], 50)))]
        report = analyze(trace(*rows), limit=1)
        self.assertEqual(report["situations"][0]["events"], ["night", "rain"])
        self.assertEqual(report["coverage"]["situationGroups"], 3)
        self.assertEqual(report["hotspots"], [])

    def test_percentile_and_comparison(self):
        source = (json.dumps({"f": i, "ms": i}).encode() for i in range(1, 101))
        report = analyze(source, view="compare", baseline=trace({"f": 0, "ms": 100}))
        self.assertEqual(report["summary"]["p50Ms"], 50)
        self.assertEqual(report["summary"]["p95Ms"], 95)
        self.assertEqual(report["summary"]["p99Ms"], 99)
        self.assertEqual(report["compare"]["deltaP95Ms"], -5)
        self.assertFalse(report["compare"]["sameObservedMix"])
        self.assertIsNone(report["compare"]["deltaGpuP95Ms"])
        frame = {"f": 2, "ms": 14, "serial": 52, "ctx": {"region": "map.1"}}
        report = analyze(trace(frame, {"gpu": 52, "ms": 7}), view="compare",
                         baseline=trace(frame, {"gpu": 52, "ms": 3}))
        self.assertTrue(report["compare"]["sameObservedMix"])
        self.assertEqual(report["compare"]["deltaGpuP95Ms"], 4)

    def test_malformed_data_never_echoes_a_path(self):
        for bad in ("", "[]", "{", '{"f":1,"ms":true}', '{"f":1,"ms":NaN}',
                    '{"f":1,"ms":-1}', '{"f":1,"ms":1,"ms":5}', '{"f":1,"ms":1,"ctx":{"eye":[2]}}',
                    '{"f":1,"ms":9,"ctx":{"region":"/secret"}}', '{"f":1,"ms":3,"s":{"C:/secret":2}}',
                    '{"f":1,"ms":1}\n{"f":1,"ms":2}', '{"gpu":3,"ms":1}'):
            with self.subTest(bad=bad), self.assertRaises(ValueError) as error:
                analyze(io.StringIO(bad))
            self.assertNotIn("secret", str(error.exception))
        for args in ({"view": "frame"}, {"view": "compare"}, {"budget_ms": -1},
                     {"cell_size": 0}, {"limit": 101}, {"limit": True}, {"budget_ms": math.inf}):
            with self.subTest(args=args), self.assertRaises(ValueError):
                analyze(trace({"f": 1, "ms": 8}), **args)

    def test_contrast_uses_only_same_view_and_known_measurements(self):
        def row(i, ms, yaw, sim):
            return {"f": i, "serial": i, "ms": ms, "ctx": {"region": "pier", "yaw": yaw},
                    "s": {"sim": sim}}
        report = analyze(trace(row(1, 10, 0, 4), row(2, 8, 2, 1), row(3, 34, 0, 22),
                               row(4, 33, 0, 18), {"gpu": 3, "ms": 31, "p": {"fog": 20, "water": 8}},
                               {"gpu": 1, "ms": 6, "p": {"fog": 1}}))
        contrast = report["contrast"]
        self.assertEqual(contrast["inBudgetPeers"], 1)
        self.assertEqual([(r["label"], r["deltaMs"]) for r in contrast["increases"]],
                         [("fog", 19), ("sim", 18)])
        self.assertEqual(analyze(trace(row(3, 34, 0, 22)))["contrast"]["increases"], [])

    def test_timeline_has_bounded_consecutive_buckets_and_independent_peaks(self):
        rows = [{"f": i, "serial": 1000 + i, "ms": 10} for i in range(1, 241)]
        rows[0].update(ms=40, ctx={"memory": {"footprintBytes": 123}})
        rows[1].update(ctx={"memory": {"footprintBytes": 789}})
        rows[239]["ms"] = 55
        report = analyze(trace({"f": 0, "ms": 1000, "startup": True}, *rows,
                               {"gpu": 1002, "ms": 18}, {"gpu": 1001, "ms": 7}), limit=1)
        timeline = report["timeline"]
        self.assertEqual(len(timeline), 120)
        self.assertEqual(sum(b["frames"] for b in timeline), 240)
        self.assertEqual(sum(b["overBudget"] for b in timeline), 2)
        self.assertEqual(timeline[0], {"firstFrame": 1, "lastFrame": 2, "frames": 2,
                                      "worstFrame": 1, "ms": 40, "overBudget": 1, "gpuSamples": 2,
                                      "gpuMs": 18, "memorySamples": 2, "memoryMetric": "footprintBytes",
                                      "memoryBytes": 789})
        self.assertEqual(timeline[-1]["worstFrame"], 240)
        self.assertIsNone(timeline[-1]["gpuMs"])
        self.assertIsNone(timeline[-1]["memoryBytes"])
        self.assertIsNone(report["endurance"]["elapsedSeconds"])

    def test_sparse_memory_and_history_are_separate(self):
        history = {"metric": "rssBytes", "samples": 41, "firstBytes": 20, "lastBytes": 30,
                   "peakBytes": 900, "firstTime": 0, "lastTime": 100, "peakTime": 10,
                   "firstFrame": 1, "lastFrame": 993, "peakFrame": 100}
        data = trace(
            {"f": 991, "ms": 11, "ctx": {"memory": {"textureBytes": 12, "unknownTextures": 2}}},
            {"f": 992, "ms": 30, "ctx": {"memory": {"rssBytes": 40, "availableBytes": 120}}},
            {"f": 993, "ms": 8, "ctx": {"memory": {"rssBytes": 30}, "memoryHistory": history}})
        report = analyze(data)
        self.assertEqual(report["memoryMetric"], "rssBytes")
        self.assertEqual(report["memoryHistory"], {**history, "deltaBytes": 10})
        self.assertEqual(report["memory"]["rssBytes"]["deltaBytes"], -10)
        self.assertEqual(report["memory"]["rssBytes"]["peakFrame"], 992)
        self.assertEqual(report["memory"]["rssBytes"]["samples"], 2)
        self.assertNotIn("unknownTextures", report["memory"])
        self.assertIsNone(report["memory"]["availableBytes"]["deltaBytes"])
        self.assertIsNone(report["timeline"][0]["memoryBytes"])
        self.assertIsNone(report["frameHistory"])
        self.assertIsNone(report["endurance"]["deltaP95Ms"])

    def test_no_memory_unit_substitution(self):
        data = trace({"f": 1, "ms": 20, "ctx": {"memory": {"workingSetBytes": 12}}},
                     {"f": 2, "ms": 10, "ctx": {"memory": {"wasmHeapBytes": 23}}})
        report = analyze(data)
        self.assertIsNone(report["memoryMetric"])
        self.assertEqual(set(report["memory"]), {"workingSetBytes", "wasmHeapBytes"})
        self.assertTrue(all(b["memoryBytes"] is None for b in report["timeline"]))

    def test_endurance_discloses_changed_conditions_and_retained_window(self):
        rows = [{"f": 900 + i, "t": 100 + i * .01, "ms": 10 if i < 30 else 24,
                 "ctx": {"region": "pier", "events": [] if i < 30 else ["rain"]}}
                for i in range(60)]
        history = {"frames": 959, "windowFrames": 120, "firstP95Ms": 14, "lastP95Ms": 23,
                   "firstFrame": 1, "lastFrame": 959, "firstTime": .01, "lastTime": 100.59}
        rows[-1]["ctx"]["frameHistory"] = history
        report = analyze(trace(*rows))
        self.assertEqual(report["frameHistory"], {**history, "deltaP95Ms": 9})
        self.assertEqual(report["endurance"]["deltaP95Ms"], 14)
        self.assertEqual(report["endurance"]["windowFrames"], 30)
        self.assertAlmostEqual(report["endurance"]["elapsedSeconds"], .614)
        self.assertFalse(report["endurance"]["sameObservedMix"])
        self.assertEqual(report["endurance"]["confidence"], "descriptive")
        self.assertEqual(report["summary"]["frames"], 60)

    def test_resources_rank_by_associated_loss_and_do_not_add_occurrences(self):
        wait = {"kind": "type_wait", "id": "type.0", "count": 3}
        load = {"kind": "type_load", "id": "type.0", "count": 1, "ms": .5}
        pacing = {"endFrameMs": 2, "nextFrameMs": 4}
        rows = [{"f": 11, "ms": 27, "body": 21, "ctx": {"resources": [wait, load], "pacing": pacing,
                 "streaming": {"pendingTypes": 3, "pendingVariants": 8, "stalls": 10}}},
                {"f": 12, "ms": 21, "ctx": {"resources": [wait], "streaming": {"stalls": 12}}}]
        result = analyze(trace(*rows), budget_ms=16)
        self.assertEqual(result["summary"]["lostMs"], 16)
        self.assertEqual(result["resources"][0], {"kind": "type_wait", "id": "type.0", "frames": 2,
                         "overBudget": 2, "lostMs": 16, "msSamples": 0, "peakMs": None,
                         "worstFrame": 11, "confidence": "association"})
        self.assertEqual(result["resources"][1]["peakMs"], .5)
        self.assertEqual(result["resources"][1]["lostMs"], 11)
        self.assertEqual(result["streaming"]["stallDelta"], 2)
        self.assertEqual(result["streaming"]["peaks"]["pendingVariants"], 8)
        detail = analyze(trace(*rows), view="frame", frame=11)["frame"]["ctx"]
        self.assertEqual(detail["resources"], [wait, load])
        self.assertEqual(detail["pacing"], pacing)
        rows[1]["ctx"]["streaming"]["stalls"] = 1
        self.assertIsNone(analyze(trace(*rows))["streaming"]["stallDelta"])

    def test_reject_unsafe_diagnostic_fields(self):
        load = {"kind": "type_load", "id": "type.5"}
        for ctx in ({"resources": [load] * 2}, {"resources": [{**load, "id": "type.65536"}]},
                    {"resources": [{**load, "kind": "arbitrary"}]}, {"resources": [{**load, "count": 0}]},
                    {"resources": [{**load, "id": "type.secret"}]}, {"resources": [{**load, "ms": math.inf}]},
                    {"memory": {"textureBytes": True}}, {"memory": {"rssBytes": 20, "footprintBytes": 1}},
                    {"memoryHistory": {}}, {"frameHistory": {"frames": 0}}, {"streaming": {"stalls": -1}},
                    {"pacing": {"nextFrameMs": 1, "endFrameMs": -1}}):
            with self.subTest(ctx=ctx), self.assertRaises(ValueError) as error:
                analyze(trace({"f": 5, "ms": 20, "ctx": ctx}))
            self.assertNotIn("secret", str(error.exception))

    def test_cli_pipe(self):
        command = [sys.executable, "-B", "tools/pulse/analyze.py", "-", "--frame", "0"]
        ok = subprocess.run(command, input='{"f":0,"ms":8}\n', cwd=ROOT, capture_output=True, text=True)
        self.assertEqual(ok.returncode, 0, ok.stderr)
        self.assertEqual(json.loads(ok.stdout)["frame"]["ms"], 8)
        bad = subprocess.run(command, input="broken", cwd=ROOT, capture_output=True, text=True)
        self.assertEqual(bad.returncode, 2)
        self.assertEqual(bad.stdout, "")
        self.assertIn("line 1", bad.stderr)


if __name__ == "__main__":
    unittest.main()
