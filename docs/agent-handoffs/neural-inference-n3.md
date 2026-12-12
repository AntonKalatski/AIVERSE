# neural-inference — N3 handoff (integer path, deterministic mode)

Branch: claude/project-thread-xz5vd8. Tested SHA: 49265113.

## What changed
- `engine/neural/NeuralQuant.h` (new): `quantizeMultiplier` (float scale ratio -> M in [2^30, 2^31) + shift n, via frexp),
  `requantize(acc, M, n) = (int64(acc) * M + 2^(n-1)) >> n`, saturation, and per-element kernels `Quantize` (Quantize /
  DequantizeLinear, round half to even), `QMatMul` (QLinearMatMul, batch broadcast, per-tensor or per-column) and `QConv`
  (QLinearConv, groups, dilation, padding, int32 bias, per-channel). Accumulation in int32 in a fixed order.
- `GpuNeural.h`: bodies for the three kinds from the same element functions; GLSL requantize via `imulExtended` /
  `uaddCarry`, MSL via `long` (`#ifdef __METAL_VERSION__`); rounding `RINT` = roundEven / rint / std::nearbyint.
- `NeuralSession`: planner ops for the four ONNX QOperator nodes (int8 and uint8, zero points, per-axis scales);
  `SessionOptions::deterministic` accepts only bit-exact operators and refuses float math (Gemm, Softmax, ...) with an
  error that names the node.
- Catalog rows `neural.int_gemm`, `neural.quantize` (BitExact); docs/neural.md status, docs/compute-gpu.md.
- Fixture model `quant_policy` (tools/neural/make_fixtures.py case 9, onnxruntime reference); GPU fixture `quantized`
  compared bit for bit, normal and split dispatch (53).

## Tests (real, this container)
- `neural_tests`: PASS; quant_policy CPU vs onnxruntime max error 0. Report docs/evidence/neural-inference-n3-cpu.json.
- `compute_gpu_vulkan` (lavapipe): all twins PASS; neural quantized bit-exact (max err 0), also split. Report docs/evidence/neural-inference-n3-vulkan.json.
- `compute_gpu_gles` (llvmpipe, EGL surfaceless): all twins PASS; quantized bit-exact. Report docs/evidence/neural-inference-n3-gles.json.
- `check_numeric_mode`: ok. `compute_twin_catalog`: the neural rows pass; the run currently fails on
  engine/net/lockstep/TimeTravel.h (another thread's exempt marker missing from the catalog), not on this stage.
- Metal: NOT RUN (Mac thread). Android: NOT RUN.

## Known gaps
- No in-engine quantizer: float models are quantized offline with onnxruntime static quantization (QOperator format,
  calibration set). `saveOnnx` writes every int tensor as INT64, so a quantizer that saves through it needs dtype
  preservation first.

## Next
N4: ECS `NeuralPolicy` component and batched system, dataset recorder, tools/neural train + export (+ quantize) scripts.
