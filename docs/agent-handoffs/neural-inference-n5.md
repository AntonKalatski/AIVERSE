# neural-inference — N5 handoff (consumers: locomotion, image upscale)

Branch: claude/project-thread-xz5vd8. Tested SHA: d0f62956.

## What changed
- `engine/neural/NeuralMotion.h/.cpp` (CMake `aiverse_neural_motion` = aiverse_neural + aiverse_motionweave_core):
  Motion Director provider `neural.locomotion` (`registerNeuralMotionProviders(registry, resolve)`), params
  `model`, `speed`, `rootBone`, `phase`; `LocomotionSpec` sidecar `<model>.onnx.json`; `locomotionDataset()`.
- `engine/neural/NeuralImage.h/.cpp` (in aiverse_neural): `NeuralImageFilter` (tiles + halo, CPU / GPU backend),
  `resizeBilinear`, `psnrRgb`, PPM read / write.
- `engine/neural/NeuralDataset.h/.cpp`: SYNDS1 moved out of NeuralPolicy into aiverse_neural (no engine dependency).
- `tools/neural/train_upscaler.py` (numpy, Pillow, onnx). Fixtures: humanoid_locomotion.onnx(+.json),
  upscale_x2.onnx (14 devlog render frames, 24 features, 7000 steps), meadow_192x128.ppm (held out).
- NeuralPolicy.h comment reworded (genre_free_engine CTest failed on main since 1a0196f3).

## Tests (real, this container)
- `neural_motion_test`: 2.0 m/s unseen speed, error 0.027 rad vs authored gait (nearest trained gait 0.18); root at
  (1.000, 3.000) as expected; missing model reported. Report docs/evidence/neural-inference-n5-motion.json.
- `neural_image_test`: 28.10 dB vs bilinear 27.49 dB on the held-out frame; tiled = one tile. Report n5-image.
- `neural_policy_test`, `neural_tests`: PASS (n5-policy).
- `check_engine_genre_free`: the neural hit is gone. `compute_twin_catalog`: OK. `check_numeric_mode` fails on
  apps/editor/core/MapCollab.cpp (another thread), not on this stage.
- Mac / Android: NOT RUN.

## Known gaps / next
- No render-graph pass keeping frames on the GPU (texture <-> buffer copy belongs to the render owner); no trained
  denoiser yet; the upscaler gain on fine foliage is small (+0.6 dB).
- N6: MCP ops (neural_model_info, neural_run, neural_benchmark, neural_dataset_*), Studio panel, skill aiverse-neural.
