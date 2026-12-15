"""Ensure incompatible captures cannot silently pass the device regression gate."""
from copy import deepcopy
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools/pulse"))
from regression import compare


def report():
    return dict(schema=1, view="survey", fps=60, seed="1", map=0, size="960x540",
                profileSha256="a"*64, gameJsonSha256="b"*64, clientSha256="c"*64,
                lanes=[dict(row=0, startX=1, endX=10, z=2, frames=120, worstFrame=31,
                            overBudget=1, lostMs=8, peakMs=24, p95Ms=10, bodySamples=120,
                            bodyP95Ms=5, gpuSamples=120, gpuP95Ms=6, captureSha256="e"*64,
                            routeSha256="d"*64, memoryPeak={"rssBytes": 100*1024**2})])


def series(letter, **spikes):
    data = report()
    times = [10000]*120
    for frame, value in spikes.items():
        times[int(frame[1:]) - 2] = value * 1000
    data["lanes"][0].update(firstFrame=2, intervalsUs=times, worstFrame=times.index(max(times)) + 2,
                            peakMs=max(times)/1000, captureSha256=letter*64, overBudget=len(spikes))
    return data


class Regression(unittest.TestCase):
    def test_frame_spikes_and_repeat(self):
        base = series("a", f8=42)
        cand = series("b", f31=26)
        result = compare(base, cand)
        self.assertEqual(result["status"], "pass")
        self.assertEqual(result["spikes"][0], dict(row=0, frame=31, beforeMs=10, afterMs=26,
                         deltaMs=16, count=1, repeatMs=None, matchedFrame=True, classification="isolated"))
        self.assertEqual(compare(base, cand, fail_spikes="all")["status"], "regression")
        cand = series("b", f31=26, f56=39)
        again = series("c", f31=28, f57=36)
        self.assertEqual(compare(base, cand)["spikes"][0]["classification"], "multiple")
        result = compare(base, cand, repeat=again)
        self.assertTrue(result["repeated"])
        self.assertEqual(result["spikes"][0]["classification"], "repeated")
        self.assertEqual(result["regressions"][0]["worstFrame"], 31)
        self.assertEqual(result["spikes"][0]["repeatMs"], 28)
        self.assertEqual(compare(base, cand, repeat=again, fail_spikes="none")["status"], "pass")
        self.assertEqual(compare(base, cand, repeat=series("d", f32=28))["status"], "pass")
        self.assertEqual(compare(base, series("b", f8=43, f31=16))["spikes"], [])

    def test_legacy_and_invalid_series(self):
        legacy = report()
        cand = series("b", f31=45)
        self.assertFalse(compare(legacy, cand)["spikes"][0]["matchedFrame"])
        with self.assertRaises(ValueError):
            compare(legacy, cand, repeat=cand)
        for key, value in (("clientSha256", "d"*64), ("replaySha256", "b"*64)):
            again = series("c", f31=44)
            again[key] = value
            with self.assertRaises(ValueError):
                compare(legacy, cand, repeat=again)
        for bad in (dict(firstFrame=True), dict(intervalsUs=[]), dict(p95Ms=8), dict(worstFrame=8),
                    dict(intervalsUs=[False]*120), dict(intervalsUs=[-3]*120)):
            other = deepcopy(cand)
            other["lanes"][0].update(bad)
            with self.assertRaises(ValueError):
                compare(legacy, other)

    def test_deltas(self):
        base = report()
        other = deepcopy(base)
        other["clientSha256"] = "f"*64
        lane = other["lanes"][0]
        lane.update(p95Ms=11, bodyP95Ms=4, gpuP95Ms=6.9)
        self.assertEqual(compare(base, other)["status"], "pass")
        lane.update(p95Ms=11.2, bodyP95Ms=6.1, gpuP95Ms=9, memoryPeak={"rssBytes": 140*1024**2})
        findings = compare(base, other)["regressions"]
        self.assertEqual([r["metric"] for r in findings], ["p95Ms", "bodyP95Ms", "gpuP95Ms", "rssBytes"])
        self.assertTrue(all(r["worstFrame"] == 31 for r in findings))

    def test_incomparable(self):
        for field in ("profileSha256", "gameJsonSha256", "map", "size", "seed"):
            other = report()
            other[field] = "3"*64 if field.endswith("Sha256") else 2
            with self.assertRaises((ValueError, TypeError)):
                compare(report(), other)
        for changes in (dict(routeSha256="a"*64), dict(gpuSamples=10), dict(memoryPeak={}),
                        dict(bodyP95Ms=False), dict(p95Ms=float("inf")), dict(peakMs=-1)):
            other = report()
            other["lanes"][0].update(changes)
            with self.assertRaises(ValueError):
                compare(report(), other)
        with self.assertRaises(ValueError):
            compare(report(), report(), ms=float("nan"))

    def test_gpu_mode(self):
        base, cand, again = series("a"), series("b"), series("c")
        cand["gpuMode"] = "1"
        self.assertEqual(compare(base, cand, repeat=again)["status"], "pass")
        again["gpuMode"] = "isolated"
        with self.assertRaises(ValueError):
            compare(base, cand, repeat=again)
        for mode in ("isolated", "unknown", 1, True, None):
            cand["gpuMode"] = mode
            with self.assertRaises(ValueError):
                compare(base, cand)

    def test_missing_gpu(self):
        data = report()
        data["lanes"][0].update(gpuSamples=0, gpuP95Ms=None)
        self.assertEqual(compare(data, data)["unavailable"], [{"row": 0, "metric": "gpuP95Ms"}])


if __name__ == "__main__":
    unittest.main()
