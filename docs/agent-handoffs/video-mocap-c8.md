# Video mocap (MIMIC) — stage C8 handoff: mocap_* editor operations

- Branch: `claude/project-thread-3361bp`. Stage commits `28a187a7` (ops, CMake flag, tests, skill, docs) and
  `9b44b9c0` (test numbers); merged with origin/main at `a0822371`. Tested tree `9b44b9c0`, evidence
  `docs/evidence/video-mocap-c8-merged-linux.json` (flag ON) and `docs/evidence/video-mocap-c8-flag-off-linux.json` (flag OFF, at `c895a115`, which adds only the ON evidence).
- Area rules: [docs/agents/motionweave.md](../agents/motionweave.md) section "Video mocap (MIMIC)".

## What changed

- CMake option `AIVERSE_VIDEO_MOCAP` (OFF until 4.2.0). ON adds `apps/editor/core/MocapOps.cpp` to
  `aiverse_editor_core` (links aiverse_neural, aiverse_video) and registers the operations in `Workspace.cpp`.
- Operations: `mocap_estimators`, `mocap_list`, `mocap_import`, `mocap_estimate`, `mocap_get`, `mocap_process`,
  `mocap_solve` (arguments and rules in the area doc and in the motionweave skill section "Video mocap").
  `mocap_import` / `mocap_estimate` / `mocap_process` return `{capture: summary, ...reports}`.
- Captures: `<project>/mocap/<name>.landmarks.json` (native format + `mimic` meta: origin, file / video, detected,
  estimator, steps) and `<name>.face.json`. Project-relative paths only, names `[A-Za-z0-9_-]{1,64}`, 256 MB input cap,
  no process is started.
- `mocap_solve` writes the clip through `modeling_edit` (revision check, undo, Studio refresh) and can append it to a
  Motion Director sequence (`motion_get` / `motion_set` with `expectedSequenceRevision`).
- Tests: `tests/animation/video_mocap_ops.py` (CTest `animation_video_mocap_ops`, flag ON),
  `tests/animation/video_mocap_flag_off.py` (CTest `animation_video_mocap_flag_off`, flag OFF).

## Test evidence (Linux container)

- `animation_video_mocap_ops`: synthetic walker, 90 frames as a MediaPipe-style world file (4 mm noise, one lost
  frame) and as a projected 2D track (0.6 px noise). Clean jitter 0.0158 -> 0.0048, 26 values filled; foot slide
  0.437 -> 0.003 m/s, 6 contact segments, no penetration; lift with the true focal: mean depth 3.61 m against 3.67 m;
  solve scale 0.999; clip with hips / leg / arm channels lands in the model (revision 2, then 3 for the lifted
  track) and in a Motion Director sequence; error paths: overwrite, path escape, missing file, bad window, revision
  conflict, missing video, unknown estimator, missing model.
- All C1–C7 mocap tests, `video_mocap_gpu_vulkan` (lavapipe) and `_gles` (Mesa surfaceless), and
  `animation_motion_director_ops` pass on the merged tree with both flags ON.
- Flag OFF: aiversemcp lists no `mocap_*` tool.
- Guards: check_numeric_mode ok, check_twin_catalog OK, genre guard OK. check_layers fails on main because of other
  threads' files (`engine/neural/NeuralMotion.*` -> animation director, `engine/platform/web/WebXrHost.h`); the
  evidence command checks that none of its NEW lines name mocap files.

Finding: `lib::animation::suggestHumanoidRoles` leaves `chest` unmapped on a hips/spine/chest/upperChest rig and the
test rig's `toeL/R` too; the solver reports them in `missingRoles` and still drives the spine chain.

Not run: Metal and Android (Mac gate via the coordinator); `mocap_estimate` on a real RTMPose ONNX (no model file in the
container; the op is covered by the C7 estimator test and its error paths here).

## Next

C9: Studio panel (video with keypoint overlay, confidence per joint, contacts timeline, solve onto the selected model,
webcam live preview), native tool group in `apps/studio-native/StudioTools.h`, panel gated by the flag.
