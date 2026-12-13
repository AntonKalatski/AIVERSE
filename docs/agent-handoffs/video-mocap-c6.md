# Video mocap (MIMIC) — stage C6 handoff: GPU twins

- Branch: `claude/project-thread-3361bp`. Stage commit `ec09c657` (C6 code), merged with origin/main at `6d18c6b2`
  (tested tree, evidence `docs/evidence/video-mocap-c6-merged-linux.json`).
- Area rules: [docs/agents/motionweave.md](../agents/motionweave.md) section "Video mocap (MIMIC)", twin table.

## What changed

- `engine/animation/capture/GpuCapture.h` — eight kernels from one body each (Vulkan / GLES 3.1 / Metal via
  `spatial::gpuKernelSource`): LOESS smoothing (frame x joint, fit in tau/h so float matches the CPU's double), bone
  normalisation, lifting frame scale, pose solve (body frames, limbs with hinge normals, topological FK, hips
  translation for Full / InPlace / None), fingers (after the body, on the same world scratch), face channels from 68
  points, face smoothing, foot lock with knee IK. Pack / unpack helpers (`gpuPackTrack`, `gpuPackRig`,
  `gpuPackFingerRig`, `gpuPackHands`, `gpuPackFace68`, `gpuPackFootTargets`, `gpuUnpackPoses`, ...). Chunks of
  `kMaxGpuQueryEntries` threads; rigs above 256 bones go to the CPU.
- `FootContacts.h`: `lockFeet` split into `footLockTargets` (sequential runs) + `lockFootFrame` (per frame, twinned);
  behaviour unchanged (CPU tests pass with the same numbers).
- `engine/compute/ComputeTwinCatalog.h`: 8 Tolerance rows `animation.capture_*` and 3 Exempt rows with reasons
  (One Euro recurrence / medians, lifting near/far search, contacts / ground / root). Exempt markers added to the CPU
  headers.
- Tests: `tests/render/video_mocap_gpu_fixture.h` + mains `video_mocap_gpu_{vulkan.cpp,gles.cpp,metal.mm}`, CTest
  `video_mocap_gpu_vulkan` / `_gles` / `_metal` (label ANIMATION, SKIP 77 without a device).

## Test evidence (Linux container, Vulkan lavapipe)

Measured maxima against the CPU (stated bounds in GpuCapture.h):
LOESS 1.13e-5 m on a 162,216-frame clip (crosses the dispatch slice) and 4.44e-3 px on an image track; bones 7.2e-7 m;
lift scale exact; body solve 3.6e-5 deg and fingers 4.4e-5 deg over 240 frames x 53 bones x 3 root modes; hips exact;
face channels exact, smoothing 1.2e-7; foot lock 1.3e-6 m. CPU tests animation_video_mocap_* unchanged and passing.
check_layers OK, check_twin_catalog OK, genre guard unchanged (pre-existing debt), site check 0 errors.
check_numeric_mode fails on main because of `apps/editor/core/MapCollab.cpp` (another thread), not run in evidence.

Not run: GLES (no EGL in the container), Metal and Android (Mac gate via the coordinator).

## Next

C7: `PoseEstimator` registry and backends (import, sidecar with a MediaPipe example in tools/, neural via SYNAPSE
ONNX with frames from REEL `VideoFrameReader`).
