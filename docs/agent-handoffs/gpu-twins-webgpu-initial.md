# 5.0 GPU twins in the browser

Continue the existing WebGPU page and the native reference fixtures on
`claude/project-thread-ewbez9`, synced with main at `def1dbed92517171747dee9c46c3dd68be4b7b81`.
First make the existing browser runner fail a verification run on missing kernels,
invalid summaries, empty runs, duplicate results, browser errors, failures and skips.
Exercise the existing 21 GPU families in a real browser with their original tolerances.
Preserve the recording workflow and the opt-in behaviour of production GPU paths.
Review actual numeric failures separately with their algorithm owners.

## 2026-12-16 — strict browser verdict

Code `49302dd7aa630801590e96dc5fc6e518eb6dedd1` on `claude/project-thread-ewbez9`.
See `docs/features/gpu-twins-webgpu.json` for the exact runner, tests, CMake and
documentation paths. The recording path remains available, with no runtime,
shader, API or save-format change. The Mac flags in `tools/webgpu/chrome_flags.mjs`
select Metal by default. Windows and Linux defaults are unchanged.

- Emscripten 6.0.13 Release with warnings as errors built `aiverse_compute_gpu_web`.
- `docs/evidence/webgpu-twin-checks.json`: Node flags and verdict regression tests
  passed. The runner served a relative build directory and reported Apple Metal in
  installed Chrome. Noise passed. Expecting two families from the same one-family
  selection returned failure as required.
- The first full run with the previous 108-kernel pack reached 16/21 on Apple Metal
  (no skips). Missing programs blocked modeling-bake, neural, destruction and LIQUA.
  Audio notes synthetic/chunked measured 0.00245 and 93.6 dB against 0.002 and 70 dB.
  With the former Mac flags, SwiftShader stopped before a complete summary.
  Neither run is counted as a pass. External CI NOT RUN.

Next: translate the missing compute corpus with SPIR-V-enabled Tint, correct the
audio discrepancy at source without changing tolerances and rerun all 21 families.
The Mac standalone Tint distribution tested here lacks the SPIR-V reader.

## Follow-up from 88e5b10102aeb296dc94cd6b3041c11c9d20b658

The strict runner from 03287e4885 passed twice on Chrome WebGPU (Apple Metal)
with all 21 families, zero skips and no missing shaders. See
docs/evidence/webgpu-note-phase.json and docs/agent-handoffs/webgpu-note-phase.md
for the tested audio revision, locally rebuilt WGSL inputs and accuracy.
Native Vulkan/GLES runs and shipped pack regeneration remain open.

## Incremental compute pack plan

5.0 delivery follow-up on the same branch, main 5e16bb0805 already included.
The 21-family rerun used a local pack assembled from a prebuilt pack and
new compute translations. Bring that step into tools/webgpu/wgsl_pack.py.
Preserve existing shader keys and graphics pairs, reject malformed or
conflicting inputs before writing, and verify against the tested browser pack.
