#!/usr/bin/env python3
"""tools/perf/pose_regress.py against a fake renderbench: baseline handling, image and timing regressions."""
import json
import os
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
TOOL = ROOT / "tools" / "perf" / "pose_regress.py"

FAKE = r'''#!/usr/bin/env python3
import json, os, sys
a = sys.argv[1:]
opt = lambda k: a[a.index(k) + 1]
pose, ppm, rep = opt("--start"), opt("--capture"), opt("--output")
shade = int(os.environ.get("FAKE_SHADE", "100"))
p95 = float(os.environ.get("FAKE_P95", "16"))
once = os.environ.get("FAKE_SLOW_ONCE")  # marker file: the first measurement is slow, then normal
if once and os.path.exists(once):
    os.remove(once)
    p95 = 30.0
w, h = 32, 16
with open(ppm, "wb") as f:
    f.write(b"P6\n%d %d\n255\n" % (w, h))
    f.write(bytes([shade if (x + y) % 2 else 50 for y in range(h) for x in range(w) for _ in range(3)]))
r = {"walkPose": pose, "complete": True, "walk": {"framePacing": {"frames": 120, "p50Ms": 8.0, "p95Ms": p95, "maxMs": p95 + 2}}}
assert os.environ.get("AIVERSE_GPU_PASSES") == "1"
gpu = os.environ.get("FAKE_GPU")  # GPU frame span p50 (ms): the device has a GPU timeline
if gpu:
    g = float(gpu)
    r["gpuPasses"] = {"enabled": True, "frameSpan": {"frames": 118, "p50Ms": g, "p95Ms": g * 1.1, "maxMs": g * 1.3}}
json.dump(r, open(rep, "w"))
'''


def run(tmp: Path, *extra, **env):
    e = dict(os.environ, **{k: str(v) for k, v in env.items()})
    e.pop("GITHUB_STEP_SUMMARY", None)
    e.pop("GITHUB_ACTIONS", None)
    # Relative binary, output and baseline paths on purpose (as in perf-regress.yml): the tool must
    # resolve them before renderbench runs in the recipe folder.
    cmd = [sys.executable, str(TOOL), "--renderbench", "fake.py", "--out", "cur",
           "--baseline", "base", "--scene", str(tmp / "scene" / "scene.json"), *extra]
    p = subprocess.run(cmd, capture_output=True, text=True, env=e, cwd=tmp)
    return p.returncode, p.stdout + p.stderr


def main():
    if os.name == "nt":
        print("pose_regress_test: skipped (the fake renderbench is a Python script without a Windows launcher)")
        sys.exit(77)
    with tempfile.TemporaryDirectory() as t:
        tmp = Path(t)
        fake = tmp / "fake.py"
        fake.write_text(FAKE, encoding="utf-8")
        fake.chmod(0o755)
        (tmp / "scene").mkdir()
        (tmp / "scene" / "scene.json").write_text(json.dumps({"walk": {"poses": {"a": [0, 0, 0], "b": [1, 0, 1]}}}))

        rc, out = run(tmp)
        assert rc == 0 and "no baseline" in out, out                      # no baseline: report only
        assert not (tmp / "base").exists(), "baseline must not be created implicitly"
        rc, out = run(tmp, "--update-baseline")
        assert rc == 0 and (tmp / "base").is_dir(), out                   # explicit update
        rc, out = run(tmp)
        assert rc == 0 and "identical" in out, out                         # same output: pass
        rc, out = run(tmp, FAKE_SHADE=200)
        assert rc == 1 and "image changed" in out, out                     # half the pixels changed
        rc, out = run(tmp, FAKE_P95=17)
        assert rc == 0, out                                                # +1 ms (6%): within tolerance
        rc, out = run(tmp, FAKE_P95=24)
        assert rc == 1 and "p95Ms 16.00 -> 24.00" in out and "re-measuring (2/2)" in out, out  # +50% every try
        (tmp / "slow-once").write_text("")
        rc, out = run(tmp, FAKE_SLOW_ONCE=tmp / "slow-once")
        assert rc == 0 and "re-measuring (1/2)" in out, out              # one cold hitch: re-measured, passes
        rc, out = run(tmp, FAKE_P95=24)
        summary = json.loads((tmp / "cur" / "summary.json").read_text())
        assert summary["regressions"] and summary["baseline"] == "present", summary
        rc, out = run(tmp, FAKE_GPU=5, FAKE_P95=24)
        assert rc == 0 and "not compared" in out, out                    # pacing baseline vs GPU run: skipped
        rc, out = run(tmp, "--update-baseline", FAKE_GPU=5)
        assert rc == 0, out
        rc, out = run(tmp, FAKE_GPU=5.2, FAKE_P95=24)
        assert rc == 0 and "GPU p50 5.20" in out, out                    # GPU time decides, not vsync pacing
        rc, out = run(tmp, FAKE_GPU=8)
        assert rc == 1 and "p50Ms 5.00 -> 8.00" in out, out              # GPU +60%: regression
    print("pose_regress_test: ok")


if __name__ == "__main__":
    main()
