# neural-inference — N7 handoff (web, profiler rows, saveOnnx integer types)

Branch: claude/project-thread-xz5vd8 (main frozen until v4.1.0; lands as one squash after the freeze).
Stage commits: N7a 0b2932ae (web), N7b 12ec4949 (Compute Profiler), N7c 52ffaad9 (saveOnnx). Tested SHA: 52ffaad9.

## What changed
- N7a web. CMake: the four SYNAPSE tests are built for Emscripten too and run under node with `-sNODERAWFS=1`
  (fixtures straight from the host file system). The ONNX reader and the planner report bad or unsupported models
  with exceptions caught in `loadOnnx` / `planModel`; web builds have exceptions off by default (`AIVERSE_WEB_EXCEPTIONS
  off`), where a throw aborts the page. `aiverse_neural` therefore compiles with `-fexceptions` (PRIVATE) and passes
  `-fexceptions` to the final link (INTERFACE); nothing changes in `wasm` exception mode or for targets without SYNAPSE.
  `neural_policy_test` prints the final match checksum.
- N7b profiler. `SessionOptions::profiler`, `NeuralSession::setProfiler`, `NeuralSession::stepGroups()` (consecutive
  steps of one kernel family with their catalog row), `NeuralPolicyConfig::profiler`. CPU: one `ComputeScope` per
  family run. GPU: one `GpuComputeScope` (host + timestamp) per family run, input upload counted on the first one,
  read-back bytes and the wait of a synchronous `run()` on the last one. `GpuNeuralRunner::encode(d, plan, first, end)`.
  MCP `neural_benchmark` adds `profile` (callsPerRun, cpuMs, share per row).
- N7c `saveOnnx` writes integer tensors with their own type and width (was: every integer tensor as INT64).

## Tests (real, this container)
- WebAssembly (emsdk 6.0.13, node 24, `emcmake cmake -DAIVERSE_BUILD_TESTS=ON`, `ctest -R '^neural_'`): 4/4 pass.
  Same numbers as native: fixtures max err 1.9e-6 against onnxruntime, quantized policy 111 targets, float 119,
  locomotion 0.0272 rad, upscaler 28.10 dB vs 27.49. Quantized policy match checksum 0x427dbcd702e3685a on both
  wasm32 and Linux x86-64.
- Native Linux: `neural_tests`, `neural_policy_test`, `neural_motion_test`, `neural_image_test`, `neural_mcp` pass.
  `neural_tests` profiler check: attention_block, 8 family runs, 4 catalog rows, call counts exact, outputs
  bit-identical with and without the profiler. saveOnnx: quant_policy 913 8-bit weights kept, 1779 bytes (original 1769).
- `compute_gpu_vulkan` (lavapipe) and `compute_gpu_gles` (llvmpipe) pass, including "neural profiler":
  neural.gemm 8 GPU calls in 4 frames, Vulkan 8 timed, GLES 0 timed / 8 untimed (no timestamp queries on llvmpipe),
  upload 4992 B, read-back 3728 B, profiled outputs bit-identical.
- `check_layers.py` OK, `check_numeric_mode.py` ok, `check_engine_genre_free.py` (no new debt), `compute_twin_catalog` pass.
- Not run: Metal and Android for the N7b profiler path; browser (WebGPU) run of the game with SYNAPSE.

## Next
- N8 (asked by the speech thread): Piper / VITS voices on the device — CumSum, GatherElements, GatherND, ScatterND,
  NonZero, RandomNormalLike with GPU twins, upper bounds for data-dependent dimensions and a valid length per output.
- Android run via the coordinator. After the freeze: squash into main, roadmap `ecs/neural-inference` done, devlog
  entry done, feed, site.
