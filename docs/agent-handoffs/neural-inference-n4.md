# neural-inference — N4 handoff (ECS policies, dataset, training)

Branch: claude/project-thread-xz5vd8. Tested SHA: fb15d793.

## What changed
- `engine/neural/NeuralPolicy.h/.cpp` (CMake `aiverse_neural_policy` = aiverse_neural + aiverse_engine):
  - component `NeuralPolicy`, persistent `neural.policy` v1 (model path, `Real` observation / action, choice, period,
    phase, mode Infer / Teacher / Off, record, episode, reward);
  - `installNeuralPolicy(sim, config)`: system `neural.policy` (due entities grouped by model, entity index order,
    sessions per power-of-two batch up to `maxBatch` for models with a dynamic batch dimension) and `neural.record`
    when `config.recorder` is set. Install after the observation systems, before the systems that read actions;
  - `NeuralPolicyConfig::deterministic` defaults to `kDeterministicSimulation`: the integer path only; float models
    are refused with an error that names the quantization script;
  - exact conversions `policyFloat` (Real -> double -> float) and `policyReal` (float -> FloatReal::toFixed);
  - `NeuralDataset`: SYNDS1 rows (tick, entity, episode, reward, observation, action), bytes / save / load.
- `tools/neural/train_policy.py`: behaviour cloning MLP in numpy, float ONNX export, calibrated integer export
  (QuantizeLinear, 1x1 QLinearConv with per-channel int8 weights and int32 bias, ReLU fused through the output
  range, DequantizeLinear), onnxruntime check of both.
- Fixtures `tests/neural/fixtures/seek_policy.onnx`, `seek_policy_q.onnx` (commands in the test header).
- NeuralSession: the deterministic-mode error and comment now point at the script (there is no in-engine quantizer).

## Tests (real, this container)
- `neural_policy_test`: teacher 128 targets / 300 ticks, 4800 recorded rows, SYNDS1 round trip; quantized policy
  (deterministic) 111 targets, 300 batched runs, two runs equal checksum, save/load mid-match equal checksum; float
  model refused in the deterministic mode; float policy 119 targets with deterministic = false; period/phase spread.
  Report docs/evidence/neural-inference-n4-policy.json.
- `neural_tests`: PASS. Report docs/evidence/neural-inference-n4-cpu.json.
- `compute_twin_catalog`: OK. `check_numeric_mode`: ok. No new compute kernel (the math runs in NeuralSession).
- Mac / Android: NOT RUN.

## Next
N5: consumers (neural locomotion pose source for MotionWeave, upscale / denoise pass), then N6 MCP / Studio / skill.
