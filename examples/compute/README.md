# Capture the ORCA switch on Metal

This sample uses the self-contained crowd in [GameOrcaGpuCheck.h](../../tests/compute/GameOrcaGpuCheck.h). It generates two opposing groups of walkers, runs the same scene on CPU, GPU and alternating paths, then runs the host policy. No project assets or network service are needed.

Use a macOS build directory on the configured build volume. Run from the repository root with BUILD_ROOT set.

```sh
set -eu
build="$BUILD_ROOT/compute-example"
cmake -S . -B "$build" -DCMAKE_BUILD_TYPE=Release \
  -DAIVERSE_BUILD_TESTS=ON -DAIVERSE_SPATIUM_METAL_GPU_TESTS=ON
cmake --build "$build" --parallel 3 --target aiverse_game_orca_gpu_metal aiverse_twin_bench_metal
AIVERSE_COMPUTE_REPORT_OUT="$build/capture.json" "$build/aiverse_game_orca_gpu_metal"
"$build/aiverse_twin_bench_metal" --reps 3 --sizes 2 --json "$build/bench.json"
python3 -B - "$build/capture.json" "$build/bench.json" <<'PY'
import json
from pathlib import Path
import sys
report, bench = (json.loads(Path(arg).read_bytes()) for arg in sys.argv[1:])
row = next(t for t in report["twins"] if t["id"] == "nav.orca")
assert row["live"] and row["path"] == "gpu"
assert report["capture"]["frames"] == 30 and row["captured"]["gpuCalls"] > 0
assert any(s["twin"] == "nav.orca" and s["to"] == "gpu" and s["reason"] == "mode"
           for s in report["switches"])
print("CPU time spent on the GPU path (ms per captured frame)",
      row["captured"]["gpuHostMs"] / report["capture"]["frames"])
for case in bench["results"]:
    if case["ran"]:
        assert case["parity"]["ok"]
        print(case["twin"], case["elements"], "speedup", case["speedup"])
PY
```

The host starts in Auto. Halfway through the run it requests GPU mode for `nav.orca`. Ten ticks later it captures 30 frames. In Studio, open **Compute Profiler → Switches** to inspect the reason for a change in a local match. **Live** distinguishes host cost from GPU timeline time. Missing timestamps mean that the device did not report that measurement. Compare the CPU cost with submission, wait and readback costs before choosing a path. Hardware, load and batch size affect the outcome.

The runner returns 77 when Metal is unavailable. The comparison uses checksums in deterministic mode and a bounded position error in float mode. See [the runtime contract](../../docs/compute-gpu.md#runtime-owner-and-wired-call-sites) and the [recorded example](../../docs/evidence/compute-profiler/README.md).
