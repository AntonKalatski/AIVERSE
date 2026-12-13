# neural-inference — N1 handoff (CPU runtime)

Branch: claude/project-thread-xz5vd8. Code commit: 7882b2b8 (tested SHA). Base: origin/main b6f71aad merged.

## What landed on the branch
- `engine/neural/NeuralModel.h` graph IR (ONNX names and attributes kept).
- `engine/neural/OnnxReader.{h,cpp}` protobuf wire-format reader + writer (`saveOnnx`). float/fp16/bf16/double/int8..int64/bool
  tensors; refuses external data, subgraphs (If/Loop/Scan), custom domains, junk.
- `engine/neural/NeuralOps.h` per-element CPU reference kernels (templated on float / double), shared formulas for the GPU twin:
  Pointwise (47 ops incl. erf A&S 7.1.26), MatMul (batched, Gemm alpha/beta/C, fused activation), Conv / ConvTranspose 1D/2D
  (groups, dilation, fused activation), Pool (max / avg / avg incl. pads / Lp, ceil_mode), RowStats + RowApply (softmax,
  log softmax, layer norm, instance norm), Reduce (sum, mean, max, min, prod, sumsq, L1, L2, logsumexp, argmax, argmin), Copy
  (transpose, slice incl. negative steps, concat, split, expand, tile, depth/space), Gather, Pad (constant/reflect/edge/wrap),
  Resize (nearest/linear, 5 coordinate modes, 4 nearest modes), LstmStep, GruStep (both linear_before_reset modes).
- `engine/neural/NeuralSession.{h,cpp}` planner: fixed input shapes, constant folding in double (Shape/Gather/Concat/Reshape
  chains, Cast, Range, ConstantOfShape), BatchNorm -> MulAdd or folded into the preceding Conv weights, activation fusion into
  MatMul/Conv, lifetime-based arena reuse (inputs and outputs pinned), CPU run without allocation. ~100 ONNX operator types.
- CMake `aiverse_neural` (AIVERSE::neural), CTest `neural_tests`.
- `tools/neural/make_fixtures.py` + `tests/neural/fixtures/*.onnx|.ref` (8 models, onnxruntime 1.29 CPU outputs).

## Tests (real)
`python3 tools/agents/evidence.py --id neural-inference-n1-cpu -- <build>/aiverse_neural_tests tests/neural/fixtures`
-> PASS, report docs/evidence/neural-inference-n1-cpu.json (SHA 7882b2b8). Max abs error vs onnxruntime: mlp 9.5e-7,
cnn_pose 1.9e-6, conv1d 4.8e-7, attention 9.5e-7, image_ops 8.9e-8, reduce/pointwise 4.8e-7, LSTM/GRU 1.2e-7, legacy fp16 6e-8.
Also built with -fsanitize=address,undefined: clean. Guards: compute_twin_catalog OK, numeric_mode_debt ok, genre guard unchanged.
CTest via `ctest -R ^neural_tests$` in a Release tree: 1/1 passed.

## Not done / next
- N2: GPU twins (GpuNeural.h) of the kernel groups + catalog rows neural.*, fixture compute_gpu_neural_fixture.h, GPU path in
  NeuralSession (Backend::Gpu currently refused with an error).
- CPU speed: reference loops are scalar; a blocked/SIMD CPU fast path is optional later (reference stays as is).
- Not supported yet: 3-D conv/pool, Einsum, TopK, NonZero, ScatterND, cubic resize, LSTM peepholes / custom activations,
  runtime-shaped Reshape/Slice inputs (must fold to constants).
