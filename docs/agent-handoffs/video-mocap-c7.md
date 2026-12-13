# Video mocap (MIMIC) — stage C7 handoff: pose estimators

- Branch: `claude/project-thread-3361bp`. Stage commits `88daceda` and the `keypoints` rename, merged with
  origin/main at `bb2f3ff8` (tested tree, evidence `docs/evidence/video-mocap-c7-merged-linux.json`).
- Area rules: [docs/agents/motionweave.md](../agents/motionweave.md) section "Video mocap (MIMIC)".

## What changed

- `engine/animation/capture/PoseEstimator.h` — backend interface (`estimate(ImageView) → EstimateResult`: raw
  keypoints in display pixels, crop box, optional face 68 / hands) and registry (`registerPoseEstimator`,
  `createPoseEstimator` with string options).
- `NeuralPoseEstimator.h` (needs AIVERSE::neural) — `neural` backend: top-down ONNX network through SYNAPSE (CPU or
  GPU session), SimCC (RTMPose / RTMW) and heatmap (ViTPose / HRNet) decoders, presets `rtmpose-coco17`,
  `rtmpose-halpe26`, `rtmw-wholebody133`, `vitpose-coco17`, options parser, crop tracked from the previous frame,
  whole-body face / hands split. Model files are the project's own.
- `PoseImage.h` — crop box (aspect fit, padding, from keypoints), display rotation 0/90/180/270, bilinear NCHW tensor
  with mean / std / BGR, decoders. GPU twins `GpuPoseImage.h` (3 kernels, catalog rows `animation.capture_crop_tensor`,
  `_heatmap_decode`, `_simcc_decode`).
- `CaptureVideo.h` (needs aiverse_video) — `captureFromVideo(VideoFrameReader&, PoseEstimator&)` → image-space
  CaptureTrack + keypoints + face track / hands, range, stride, progress callback.
- `tools/mocap/mediapipe_landmarks.py` — reference sidecar (MediaPipe Tasks Pose Landmarker → raw-set JSON, world or
  image landmarks, `--self-test`).

## Test evidence (Linux container)

- `animation_video_mocap_estimate`: synthetic ONNX graphs built in the test (SimCC = ReduceMax rows / columns, heatmap
  = 4x4 AveragePool, COCO 17 via a 1x1 Conv) on blob pictures: SimCC 1.23 px whole picture, 0.54 px tracked crop,
  rotated stored picture 1.23 px; heatmap 3.40 px / 0.73 px; Motion-JPEG MP4 written and read by REEL, 20 frames,
  1.23 px; registry / option errors; sidecar file contract imports with the right basis.
- `video_mocap_gpu_vulkan` (lavapipe) and `video_mocap_gpu_gles` (Mesa surfaceless, now runnable in the container
  after installing libegl1 / libgles2 / mesa): all C6 twins plus pose image twins, crop tensor and decoders exact.
- Real MediaPipe run (not in CTest: needs the pip package and the user's model): `mediapipe_landmarks.py` with
  pose_landmarker_full on `docs/devlog/media/2026-11-22-motionweave-battle/battle.mp4` → 60 frames, person in 10;
  the file imports through parseLandmarkJson (detected "landmarks", world space).
- check_layers OK, check_numeric_mode ok, check_twin_catalog OK, site check 0 errors. Genre guard fails on main
  because of `engine/neural/NeuralPolicy.h` (SYNAPSE N4, another thread), so it is not in the evidence command.

Not run: Metal and Android (Mac gate via the coordinator); a real RTMPose / RTMW ONNX (no model file in the
container; the presets follow the mmdeploy export layout).

## Next

C8: `mocap_*` editor ops and MCP behind `AIVERSE_VIDEO_MOCAP` (import file, estimate video, clean, lift, feet, solve
onto a rig, bake clip, face), Motion Director reference clip.
