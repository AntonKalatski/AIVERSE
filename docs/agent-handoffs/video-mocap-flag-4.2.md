# Video mocap (MIMIC) — flag default follows the engine version (prepared for 4.2.0)

- Branch: `claude/project-thread-3361bp` (from main `15faf360`). Main is frozen until the v4.1.0 tag: this branch
  lands after it. Evidence: `docs/evidence/video-mocap-flag-4-2-linux.json`.

## What changed

- `CMakeLists.txt`: `AIVERSE_VIDEO_MOCAP` defaults to ON when `project(AIVERSE VERSION)` is 4.2.0 or later and OFF
  before, so 4.1.x builds are unchanged and the integrator's version bump turns MIMIC on with no extra flip. An explicit
  `-DAIVERSE_VIDEO_MOCAP=OFF/ON` still wins (CMake cache).
- `docs/video-mocap.md`, `docs/agents/motionweave.md`: wording for the new default.

## Evidence

Version gate checked by `tests/animation/video_mocap_flag_gate.sh` (the exact snippet in a scratch CMake project): 4.0.0 OFF, 4.1.0 OFF, 4.2.0 ON, 4.3.1 ON.
`animation_video_mocap_ops` (flag ON build tree) passes on this tree.

## For the 4.2.0 release (integrator)

- Bumping to 4.2.0 enables the editor ops, MCP tools and the Studio "Video mocap" panel; CI then runs
  `animation_video_mocap_ops` instead of `animation_video_mocap_flag_off`.
- Flip roadmap item `motionweave/video-mocap` to `done` and the devlog entry `2026-12-13-video-mocap` status to `done`,
  run `build.py feed`. Mac gate (Metal twin `video_mocap_gpu_metal`) via the coordinator.
- Release notes: "Motion capture from ordinary video and a webcam (MIMIC)".

## Still open

- Live webcam through REEL `CameraCapture` (REEL V3, not landed yet).
- Real RTMPose / RTMW weights: the cloud container cannot reach download.openmmlab.com (or Hugging Face); needs the
  host allowed, or a device run with a downloaded model.

## RTMPose on real footage (prepared for a Mac run)

`tools/mocap/rtmpose_footage_check.py` runs `mocap_estimate` (estimator `neural`, SYNAPSE) on a clip converted to
Motion-JPEG, then `mocap_process`, and compares the 12 limb joints with an image-space reference (MediaPipe sidecar
output) in pixels and PCK@0.2 torso. Checked here end to end with `--candidate` (reference vs itself: 0 px, PCK 1.0)
and with a fake SimCC ONNX of the halpe26 shape (386/386 pictures through the real estimator path; numbers meaningless).
Real weights run on the Mac (the container cannot reach download.openmmlab.com).
