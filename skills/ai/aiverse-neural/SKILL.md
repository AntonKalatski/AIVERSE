---
name: aiverse-neural
description: Run trained ONNX networks on device with SYNAPSE (engine/neural) - bot policies as ECS state, neural locomotion for Motion Director, image upscale - CPU reference plus GPU twins, deterministic integer path, dataset recording and training scripts.
---

# SYNAPSE: neural networks on device

Read `docs/neural.md` (plan, operator table, status, accuracy) and the latest `docs/agent-handoffs/neural-inference-n*.md`
before changing the runtime. Engine code: `engine/neural/` (namespace `aiverse::neural`).

## Pick the piece

| Need | Use | CMake target |
|---|---|---|
| Run any ONNX model (inference) | `NeuralSession` (`NeuralSession.h`), `loadOnnxFile` | `AIVERSE::neural` |
| A trained policy decides for entities (bots, steering, timing) | `NeuralPolicy` component + `installNeuralPolicy(sim, config)` (`NeuralPolicy.h`) | `AIVERSE::neural_policy` |
| Record training data from matches or replays | `NeuralPolicyConfig::recorder` (`NeuralDataset`, SYNDS1) | `AIVERSE::neural_policy` |
| Gait from speed for any skeleton | Motion Director provider `neural.locomotion` (`engine/animation/director/NeuralLocomotionProvider.h`) | `AIVERSE::neural_motion` |
| Upscale / filter images of any size | `NeuralImageFilter` (`NeuralImage.h`), tiled | `AIVERSE::neural` |

## Rules

- Models are project files (`.onnx`, project-relative paths). External-data models, subgraphs and custom domains are
  refused; `neural_model_info` lists unsupported operators together.
- Every kernel has a GPU twin in `GpuNeural.h` (one body for Vulkan / GLES / Metal). Float models are checked by
  tolerance; integer models (QuantizeLinear, DequantizeLinear, QLinearMatMul, QLinearConv) bit for bit. Add a new
  operator to `NeuralOps.h` (CPU, per output element) and `GpuNeural.h` together, plus the fixture
  `tests/render/compute_gpu_neural_fixture.h` and the catalog row in `engine/compute/ComputeTwinCatalog.h`.
- Deterministic numeric mode (lockstep, replays, checksums): a policy that writes simulation state must be an integer
  model. `NeuralPolicyConfig::deterministic` defaults to the build's mode and refuses float models with a message.
  Quantize with `python3 tools/neural/train_policy.py data.synds --out p.onnx --quantize p_q.onnx`.
- Policy wiring order: observation systems, then `installNeuralPolicy`, then systems that read `action` / `choice`.
  Observations and actions are `Real`; conversion to float tensors is exact (`policyFloat`, `policyReal`).
- Batching is automatic per model (entity index order, power-of-two batch sessions up to `maxBatch`); use `period` /
  `phase` to spread decisions over ticks.
- The runtime cache (sessions) is derived state and never saved; `neural.policy` v1 is the persistent component.
- No game words in engine code or comments (CTest `genre_free_engine`).

## Workflows

1. **Train a bot policy by imitation.** Give entities `NeuralPolicy{mode = Teacher, record = true}`, let the scripted
   bot or player write `action`, run matches (or re-simulate replays) with a recorder, save `.synds`, run
   `tools/neural/train_policy.py` (add `--discrete` for choice policies), switch the entities to `mode = Infer` with
   the model path. Check with `neural_dataset_info`, `neural_model_info`, `neural_run`.
2. **Neural locomotion.** Sample looping in-place clips with their speeds through `locomotionDataset()`, write the
   sidecar (`LocomotionSpec::toJson`, `<model>.onnx.json`), train with `train_policy.py --hidden 96,96 --epochs 400`,
   set the sequence `provider: "neural.locomotion"`, `providerParams.model`. Example: `tests/neural/neural_motion_test.cpp`.
3. **Upscale.** `tools/neural/train_upscaler.py frames... --out upscale_x2.onnx`, then `NeuralImageFilter::loadFile`
   and `apply` (tile / halo options; `session.backend = Gpu` with a compute device).

## MCP

`neural_model_info`, `neural_run`, `neural_benchmark`, `neural_dataset_info` (read-only, project-relative paths).
Test: `tests/neural_mcp.py` (CTest `neural_mcp`).

## Tests

`neural_tests` (CPU vs onnxruntime), `neural_policy_test`, `neural_motion_test`, `neural_image_test`, `neural_mcp`,
GPU: `compute_gpu_vulkan` / `compute_gpu_gles` / `compute_gpu_metal` (SYNAPSE section).
