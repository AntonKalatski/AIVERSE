# SYNAPSE: on-device neural inference

SYNAPSE runs trained neural networks (ONNX) inside the engine on every platform: on the CPU as the reference and on
the GPU through the RHI compute path (Vulkan, OpenGL ES 3.1, Metal from one kernel body; WebGPU when the web backend
lands). It is shared engine code: any project uses it for any purpose, there is no per-genre path.

Target release: 4.2.0. Roadmap item: `ecs/neural-inference`. Feature manifest: `docs/features/neural-inference.json`.

## What it is for

- **Bot policies trained on matches.** A policy network maps an observation vector to action scores. Matches and
  replays are recorded into a dataset, a policy is trained outside the engine (PyTorch, `tools/neural/`), exported to
  ONNX and run by the ECS system `NeuralPolicySystem` for every entity that carries a `NeuralPolicy` component. All
  entities of one model run as one batch.
- **Neural locomotion.** A small network predicts the next pose / phase from the character state and the control
  input (learned motion matching, phase-functioned controllers). MotionWeave consumes the output as a pose source.
- **Upscaling and denoising.** Image networks (convolutions, resize, pixel shuffle) on frames or baked textures.
- **Other consumers in 4.2.0.** Mocap from ordinary video (pose estimation networks: convolutions, resize, heatmap
  argmax; RTMW3D and BlazePose behind the `PoseEstimator` interface in `engine/animation/capture/`: depthwise
  convolutions, PRelu, HardSwish, Split, SimCC heads with MatMul + Softmax) and speech synthesis (1D convolutions, transposed convolutions, recurrent layers, attention). Their needs
  shape the operator set below; they call the same `NeuralSession` API.

Training does not happen in the engine. The engine records data, loads a trained model and runs it.

## Owner, location and rules

- Code: `engine/neural/` (namespace `aiverse::neural`), CMake target `aiverse_neural` (`AIVERSE::neural`). Engine code
  does not include `libraries/`; the tabular `BehaviorLearning` library stays as it is and can feed the dataset
  recorder through its own adapter.
- No third-party runtime: the ONNX reader is a small protobuf wire-format decoder; external-data models are refused.
- Determinism follows the project's numeric mode (`docs/numeric-mode.md`):
  - **float mode** (default): float32 inference; the GPU twin is checked against the CPU reference by a stated
    tolerance. A float network output that feeds simulation is fine here because nothing needs bit identity.
  - **deterministic mode** (lockstep, input replays, checksums): a policy that feeds simulation state runs the
    **integer path**: int8 weights, int32 accumulation in a fixed order, fixed-point requantization
    (multiplier + shift). CPU and GPU produce the same bits on every machine. Float models are quantized at import
    time with a calibration set; the quantized model is a stable asset.
  - Presentation-only networks (upscale, denoise, locomotion pose output that is not simulation state) stay float in
    every mode and are checked by tolerance.
- Every operator kernel has a GPU twin from one kernel body, registered in `engine/compute/ComputeTwinCatalog.h` and
  exercised by `tests/render/compute_gpu_neural_fixture.h` in `aiverse_compute_gpu_{vulkan,gles,metal}`.
- Runtime selection uses the shared `ComputeContext` / `ComputePolicy`: Auto picks CPU or GPU per model from measured
  cost; float models switch path only between runs (Tolerance twins), integer models may switch at any run (BitExact).

## API sketch

```cpp
#include "engine/neural/NeuralModel.h"
#include "engine/neural/NeuralSession.h"

neural::NeuralModel model;
std::string error;
if (!neural::loadOnnx(bytes, model, error)) { /* report error */ }
neural::SessionOptions opt;            // backend Auto/Cpu/Gpu, gfx::Device*, ComputeContext, batch size
neural::NeuralSession session(model, opt);
session.input("obs").write(observations);   // shape-checked
session.run();                               // or submit() + ready() + fetch() for one-frame latency on the GPU
auto actions = session.output("actions");    // TensorView
```

The session plans shapes and memory once (no allocation per run), keeps intermediate tensors on the GPU between
operators and reads back only the outputs.

## Operator set

| Group (catalog id) | Operators | CPU reference | GPU twin | Check |
|---|---|---|---|---|
| `neural.gemm` | Gemm, MatMul (batched), STFT (real signal, window, onesided: a strided frame copy and a constant windowed DFT matrix) | `engine/neural/NeuralOps.h` | `engine/neural/GpuNeural.h` | Tolerance |
| `neural.conv` | Conv 1D/2D (groups, dilation, pads, strides), ConvTranspose 1D/2D | `NeuralOps.h` | `GpuNeural.h` | Tolerance |
| `neural.pointwise` | Add, Sub, Mul, Div, Pow, Max, Min (broadcast), Relu, LeakyRelu, PRelu, Sigmoid, HardSwish, Tanh, Gelu, Silu, Elu, HardSigmoid, Clip, Sqrt, Exp, Neg, Abs, Sin, Cos, Atan | `NeuralOps.h` | `GpuNeural.h` | Tolerance |
| `neural.reduce` | Softmax, LogSoftmax, LayerNormalization, BatchNormalization, MaxPool, AveragePool, GlobalAveragePool, ReduceMean/Sum/Max, ArgMax, CumSum | `NeuralOps.h` | `GpuNeural.h` | Tolerance |
| `neural.layout` | Reshape, Flatten, Squeeze, Unsqueeze, Transpose, Concat, Split, Slice, Gather, GatherElements, GatherND, ScatterND, NonZero, Resize (nearest / linear), DepthToSpace, Pad | `NeuralOps.h` | `GpuNeural.h` | Tolerance (exact for pure data movement) |
| `neural.pointwise` (random) | RandomNormal(Like), RandomUniform(Like): counter-based (integer hash of seed and element, bit-identical; Box-Muller in float) | `NeuralOps.h` | `GpuNeural.h` | Tolerance |
| `neural.recurrent` | LSTM, GRU (one thread per hidden unit per step; steps are sequential) | `NeuralOps.h` | `GpuNeural.h` | Tolerance |
| `neural.int_gemm` | QLinearMatMul, QLinearConv (int8/uint8 x int8/uint8 -> int32, fixed-point requantize, per-tensor or per-channel) | `engine/neural/NeuralQuant.h` | `engine/neural/GpuNeural.h` | BitExact |
| `neural.quantize` | QuantizeLinear, DequantizeLinear (round half to even, saturate) | `engine/neural/NeuralQuant.h` | `engine/neural/GpuNeural.h` | BitExact |

Shape-only operators (Shape, Constant, ConstantOfShape, Identity, Cast of constants) are folded at load time.

## Stages

| Stage | Content | Exit |
|---|---|---|
| N0 | This plan, roadmap item, manifest, site | roadmap shows the item in "4.2.0" |
| N1 | Tensor and graph IR, ONNX reader, CPU reference of the float operator set, `NeuralSession` on CPU | `neural_tests` CTest: every operator against hand-computed values, ONNX fixtures (MLP, CNN, 1D conv) round-trip |
| N2 | GPU twins of the float operators, GPU execution in `NeuralSession` (tensors stay on GPU), catalog entries | `compute_gpu_vulkan` (lavapipe) + GLES; Metal via Mac thread; stated tolerances |
| N3 | Integer path: quantizer with calibration, int8 kernels CPU + bit-exact GPU twin, numeric-mode selection | bit-exact fixture; deterministic-mode test |
| N4 | ECS: `NeuralPolicy` component, `NeuralPolicySystem` (batched), observation/action specs, dataset recorder from matches/replays, `tools/neural/` train + export scripts | headless match with a trained policy; persistence of the component |
| N5 | Consumers: neural locomotion pose source for MotionWeave, image upscaler / denoiser pass, API notes for mocap and speech threads | example scenes, captures |
| N6 | MCP (`neural_model_info`, `neural_run`, `neural_benchmark`, `neural_dataset_*`), Studio panel "Neural models" (inspect graph, run on sample input, CPU vs GPU profile), skill `aiverse-neural` | MCP audit, Studio capture |
| N7 | Platforms and publishing: Android/Mac runs via the coordinator, web (CPU path on WebGL2, GPU on WebGPU when available), devlog entry, roadmap done | real device evidence |
| N8 | Speech voices (VITS / Piper, asked by the speech thread): index and scan operators, data-dependent shapes, CPU speed | a real voice against onnxruntime |

## Status

N0 done (main 1a32f350). N1 done on the branch: ONNX reader, planner, CPU reference of the operator set, `neural_tests` against onnxruntime outputs.
N2 done on the branch: `GpuNeural.h` twins of all 14 kernel kinds, `NeuralSession` GPU path (`SessionOptions::backend` Gpu / Auto
with `device`; `run()` opens its own frame, `encodeGpu()` / `fetchGpu()` for a caller's frame). Check `|gpu - cpu| <= 1e-4 +
1e-3 |cpu|`, measured max error 4.8e-7 on lavapipe (Vulkan) and llvmpipe (GLES 3.1). Metal (Mac thread, main 2026-12-13): float
kernels max error 9.5e-7 (dense, norms), conv 7.2e-7, pointwise 2.4e-7, recurrent 2.1e-7; integer model bit-exact
(max err 0), also with split dispatch; neural_tests / neural_policy_test / neural_motion_test / neural_image_test PASS.
N3 done on the branch: integer path in the standard ONNX QOperator form (QuantizeLinear, DequantizeLinear, QLinearMatMul,
QLinearConv). int32 accumulation in a fixed order, requantization `(acc * M + 2^(n-1)) >> n` with `M` in [2^30, 2^31)
derived once from the float scale ratio (`quantizeMultiplier`), GLSL via `imulExtended` / `uaddCarry`, MSL via `long`.
`SessionOptions::deterministic` accepts only bit-exact operators (the integer ops plus pure data movement, Relu, Add/Sub/Mul
of integers) and refuses float math such as Gemm or Softmax with an error naming the node. Fixture `quant_policy`: CPU
equals onnxruntime bit for bit; GPU equals CPU bit for bit on lavapipe and llvmpipe, also with split dispatch. Float models
are quantized offline (onnxruntime static quantization, QOperator format, with a calibration set); the training/export
script in `tools/neural/` (N4) wraps that step.
N4 done on the branch: `engine/neural/NeuralPolicy.h` (CMake `aiverse_neural_policy`). Component `NeuralPolicy`
(persistent `neural.policy` v1: model path, observation and action as `Real`, `choice`, `period` / `phase`, mode
Infer / Teacher / Off, dataset fields), `installNeuralPolicy(sim, config)` adds the batched system `neural.policy`
(entities grouped by model, entity index order, power-of-two batch sessions up to `maxBatch`, CPU by default, GPU
backend optional) and, with a recorder, `neural.record`. The deterministic mode (default in a deterministic build)
runs only quantized models. `NeuralDataset` writes SYNDS1 rows (tick, entity, episode, reward, observation, action),
from live matches or from replays re-simulated with a recorder. `tools/neural/train_policy.py`: behaviour cloning MLP
(numpy), float ONNX export and a calibrated integer export (QuantizeLinear, 1x1 QLinearConv layers with per-channel
int8 weights, int32 bias and ReLU fused through the output range, DequantizeLinear). Test `neural_policy_test`: a
genre-free seek world, teacher 128 targets in 300 ticks, quantized policy 111 (deterministic, two runs and save/load
in the middle give the same checksum), float policy 119 with `deterministic = false`, float model refused in the
deterministic mode.
N5 done on the branch: (a) Motion Director provider `neural.locomotion` (`engine/animation/director/NeuralLocomotionProvider.h`, CMake
`aiverse_neural_motion`): phase-conditioned MLP (speed, sin/cos phase) -> joint rotations, hips translation and gait
rate; sidecar `<model>.onnx.json` names the joints; `locomotionDataset()` samples in-place clips into SYNDS1;
trained with `train_policy.py`. On the procedural humanoid, trained on 7 gaits, at the unseen 2.0 m/s the phase-aligned
mean joint error to the authored gait is 0.027 rad (nearest trained gait 0.18 rad); root path following exact.
(b) `NeuralImageFilter` (`engine/neural/NeuralImage.h`): tiled image-to-image networks (halo, clamped edges, any
size, CPU or GPU backend); `tools/neural/train_upscaler.py` trains an x2 residual ESPCN-like upscaler in numpy. On a
held-out foliage frame: 28.10 dB vs bilinear 27.49 dB (+0.6 dB; +2..3 dB on training batches of renders); tiled and
single-tile outputs identical. Not yet: a render-graph pass that keeps the frame on the GPU (needs texture <->
buffer copies in the render owner), learned denoiser model.
N6 done on the branch: MCP `neural_model_list`, `neural_model_info`, `neural_run`, `neural_benchmark`,
`neural_dataset_info` (`apps/editor/core/NeuralModelOps.cpp`, read-only, project-relative paths; test
`tests/neural_mcp.py`), Studio window "Neural Models" (`apps/studio-web/src/panels/NeuralModelsPanel.tsx`, Runtime
group, on demand), skill `skills/ai/aiverse-neural`. Capture: `tools/neural/capture_studio_panel.mjs` (web Studio
shell, neural ops from a real aiversemcp).
Compute Profiler (N7b): `SessionOptions::profiler` (or `NeuralSession::setProfiler`, `NeuralPolicyConfig::profiler`)
counts every run of consecutive steps of one kernel family as one call of its catalog row (`neural.gemm`, `neural.conv`,
`neural.pointwise`, `neural.reduce`, `neural.layout`, `neural.recurrent`, `neural.int_gemm`, `neural.quantize`) on the
path that ran it: CPU time, GPU host time plus a GPU timestamp scope per family run, input upload and output read-back
bytes. An idle profiler costs one pointer test per run; results are bit-identical with and without it (tests:
`neural_tests` CPU, `compute_gpu_*` "neural profiler"). MCP `neural_benchmark` adds `profile`: time and share per row.
N7: Metal done (above). Web (N7a): the CPU path builds for WebAssembly and the four SYNAPSE tests pass under node
(`emcmake cmake -DAIVERSE_BUILD_TESTS=ON`, then `ctest -R '^neural_'`; the test links add `-sNODERAWFS=1`): same
accuracy as native, the quantized policy match ends with the same checksum on wasm32 and x86-64 (0x427dbcd702e3685a).
Bad or unsupported models are reported by exceptions caught inside `loadOnnx` / `planModel`; web builds turn
exceptions off by default, so `aiverse_neural` compiles with `-fexceptions` and asks the final link for it (in
`AIVERSE_WEB_EXCEPTIONS=wasm` builds nothing is added). GPU on the web: the `neural` family of
`tests/webgpu/compute_gpu_web.cpp` passes on WebGPU (see `docs/webgpu.md`, W4); inside a game the twins stay on the CPU
until the web game build can wait for GPU results (W6). Android run pending (via the coordinator).

N8 (speech voices): operators CumSum, GatherElements, GatherND, ScatterND, NonZero and the Random family with GPU twins
(N8a). Data-dependent shapes (N8b): when a shape depends on values (NonZero counts, Range / Reshape / Expand /
ConstantOfShape / Slice / Pad with run-time inputs, e.g. the speech length from predicted durations), `create()` keeps
the model and the session plans at `run()` for the actual inputs: the planner runs the steps planned so far on the CPU
(probe arena, each step once), reads the value, records a `PlanGuard` (step, slot, exact values) and treats the value as
a constant from there. A run checks every guard before the next step (GPU: one frame per stretch between guards, the
guarded values are read back with the outputs prefix); a mismatch tries the other cached plans (`maxPlans`, default 4)
and then plans again. `planModel` reports such models with `dataDependent`; `planModelFor` plans for given inputs.
CPU speed (N8c): convolutions run one output row at a time (same terms, same order, bit-identical to the per-element
reference) and steps split over `SessionOptions::workers` (host `WorkerPool`; any lane count gives identical bits).
Real voices (not in the repository, GPL data; `tools/neural/compare_with_onnxruntime.py` +
`aiverse_neural_tests --compare`): Piper ru irinia medium (2755 nodes, 63 MB), 64 phonemes, noise off -> 34048 samples,
max error 5.3e-6, SNR 100.9 dB against onnxruntime; 13 guards; 0.86 s on 4 lanes of the cloud container (1.5 s of audio,
faster than real time; onnxruntime single thread 0.135 s), planning for a new length about 0.35 s. Piper en-us lessac low:
SNR 88.2 dB. With noise on, both runtimes draw different random numbers (outputs differ by design). Not yet: weights
shared between cached plans (each plan copies W), GPU run of a real voice, the faster vendor-tuned matmul / conv.

N8d (Kokoro voices, 2026-12-15): STFT and Atan (Kokoro-82M's iSTFTNet takes the STFT of its harmonic source and the
phase by atan2 written as Atan + Where); CPU fast paths for stride-1 convolutions (four output channels x 8 columns in
registers over the whole (c, kh, kw) loop), matrix products (one output row, B read along its rows) and pointwise runs
along the last axis. Each element still sums the same terms in the same order, so the fast paths stay bit-identical to
the per-element reference (`fastPathTest`). `NeuralSession::create(std::shared_ptr<const NeuralModel>, ...)` shares a
large data-dependent model between sessions instead of copying it. Fixed: a node folded at plan time in several steps
(Cast to bool = Not(Not), Sum / Mean chains) read its own pending intermediate as an empty constant (crash on
Kokoro's BERT mask). Kokoro-82M (onnx-community fp32 export, 2463 nodes, 326 MB) against onnxruntime: same length,
waveform correlation 0.97 (the harmonic source sums sines of a long phase, so float order differences grow; the
duration predictor matches to 4e-4). 3.9 s of speech in 4.4 s on 4 lanes of the cloud container (16 s before the fast
paths), plus about 1.5 s to plan each new input length. The int8 export uses DynamicQuantizeLinear / MatMulInteger /
ConvInteger (not supported). A Russian fine-tune exported with Loop / If / TopK runs after its weights are copied into
the English graph (`tools/speech/kokoro_graph.py`, docs/speech.md). The STFT basis is exact at quarter turns, so the DC and Nyquist
imaginary parts of a real signal are exactly 0 as in an FFT (`stftExactTest`); with sin(pi) = 1.2e-16 their phase
flipped between +pi and -pi and Kokoro buzzed at 4.8 kHz (sample rate / hop).

### Accuracy against onnxruntime

CPU reference vs onnxruntime 1.29 on the fixture models (`tests/neural/fixtures`): `|cpu - ort| <= 2e-5 + 2e-4 |ort|`, measured
max 1.9e-6 (conv with folded batch norm). erf uses Abramowitz-Stegun 7.1.26 (1.5e-7) on both CPU and GPU.
