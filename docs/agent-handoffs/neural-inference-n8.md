# neural-inference — N8 handoff (speech voices: operators, data-dependent shapes, CPU speed)

Branch: claude/project-thread-xz5vd8 (main frozen until v4.1.0). Asked by the speech thread (VOCE S6: Piper VITS
voices on the device). Stage commits: N8a 996e0cc0 (operators), N8b 5b1336de (data-dependent shapes), N8c 3c8aad84
(CPU speed, compare tool). Tested SHA: 3c8aad84.

## What changed
- N8a operators, CPU reference in `engine/neural/NeuralOps.h`, GPU twins in `engine/neural/GpuNeural.h`, planner in
  `NeuralSession.cpp`: GatherElements, GatherND (batch_dims), ScatterND (none/add/mul/max/min, per output element,
  rows in order), CumSum (exclusive / reverse), NonZero, RandomNormal / RandomUniform (+Like; counter-based, integer
  hash shared by CPU and GPU, `SessionOptions::seed`). Catalog rows unchanged (layout / reduce / pointwise families).
  Fixture `scatter_scan` (onnxruntime, max error 0).
- N8b data-dependent shapes: `NeedsData` inside the planner; `planModel(..., bool* dataDependent)`, `planModelFor`
  (plans for input values), `PlanGuard` in `NeuralPlan::guards`, session plans at `run()`, keeps `maxPlans` plans, GPU
  runs in frames between guards. Fixtures `dyn_len_a/b` (length regulator + NonZero; one session plans twice, the third
  run reuses the first plan). Fix: folded INT64_MAX slice ends no longer overflow `llround`.
- N8c CPU speed: `convRow` (row-wise Conv / ConvTranspose, bit-identical to the per-element kernels),
  `SessionOptions::workers` (host `WorkerPool`), incremental probe arena (each step runs once while planning).
  `aiverse_neural` links Threads. `aiverse_neural_tests --compare <model> <ref>` and
  `tools/neural/compare_with_onnxruntime.py` compare any model with onnxruntime.

## Tests (real, this container)
- `neural_tests` (native and WebAssembly under node): all PASS, incl. scatter_scan (max err 0), dyn_len a/b/a
  (T 14 / 20 / 14, 2 guards, 2 plans made, max err 0), fast CPU path bit-identical to the per-element reference with
  4 lanes, Random moments. `neural_policy_test`, `neural_motion_test`, `neural_image_test`, `neural_mcp`: PASS.
- `compute_gpu_vulkan` (lavapipe), `compute_gpu_gles` (llvmpipe): PASS, new lines "neural scatter" (max err 3.8e-7)
  and "neural dynamic shapes" (NonZero / Range at run time on the GPU, max err 0).
- Real voices (downloaded to a temporary folder, not committed: GPL training data), 4 lanes:
  Piper ru irinia medium, 64 phonemes, noise 0: 34048 samples, max err 5.3e-6, SNR 100.9 dB; 0.86 s per run
  (onnxruntime 1 thread 0.135 s); before N8c 13 s per run and 14 s planning, now about 0.35 s planning.
  Piper en-us lessac low, 40 phonemes: SNR 88.2 dB, 0.49 s.
- Not run: Metal, Android, GPU run of a real voice (lavapipe would take minutes), WebGPU pack re-record for the six
  new kernels (until then the web GPU path misses them and the CPU path runs).

## Next
- Tell the speech thread the API (done in its thread). Share weights between cached plans; GPU run of a voice on a
  real GPU (Mac / Android via the coordinator). After the freeze: squash into main, roadmap done, devlog, feed, site.
