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


class Regression(unittest.TestCase):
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

    def test_missing_gpu(self):
        data = report()
        data["lanes"][0].update(gpuSamples=0, gpuP95Ms=None)
        self.assertEqual(compare(data, data)["unavailable"], [{"row": 0, "metric": "gpuP95Ms"}])


if __name__ == "__main__":
    unittest.main()
