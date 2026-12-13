# Motion Director — stage G6 handoff (2026-12-13): GPU twin of frame evaluation

Branch `claude/project-thread-jxw6nw`. Area file: `docs/agents/motionweave.md` (Motion Director, GPU twin table).

## What landed
- `engine/animation/director/StubMotionProvider.h` split into `plan()` (resolution, key-pose overrides, per-frame
  clip phases/weights, key-pose blend indices, root sample, effector targets) and `evaluateStubFrame()` — the CPU
  reference of one frame (bind, clips, key poses, root, translate / two-bone IK / rotation effectors). `generate()`
  is plan + evaluate + measure + bake; results unchanged (core/stub/ops tests pass).
- `engine/animation/director/GpuMotionEval.h` — twin: `gpuPackMotionPlan` packs the plan (nodes, order, clip
  channels, overrides, effectors, per-frame plan rows), one thread per frame runs the same steps in a shared
  GLSL/MSL body (`gpuKernelSource`); `GpuMotionEval` evaluates in chunks of `kMaxGpuQueryEntries`.
- Catalog row `animation.director_frame_eval` (Tolerance) in `engine/compute/ComputeTwinCatalog.h`.
- Tests `aiverse_motion_director_gpu_{vulkan,gles,metal}` (fixture `tests/render/motion_director_gpu_fixture.h`:
  humanoid, curved root path, Walk + extra clip with step/cubic channels, two key poses incl. a source clip, four
  effectors incl. root-space and rotation targets). Rotation compared via 2·atan2 of a·conj(b) (magnitude-robust).

## Tests actually run (Linux container)
- lavapipe Vulkan and llvmpipe GLES: PASS. 4 s @ 30 fps (121 frames × 53 nodes) and 12 s @ 120 fps (1441 frames):
  translation 0 m, rotation 0.0032° / 0.0063°, scale 0 (bounds 1e-4 m / 0.02° / 1e-5).
- `check_twin_catalog.py`, `check_numeric_mode.py`, `check_layers.py`: OK.
- Not run: Metal runner, Android, Mac quick gate (requested through the coordinator).

## Next
G7 AI providers in ops/panel; G5 drag gizmos via InputFlow; flag ON for 4.1.0.
