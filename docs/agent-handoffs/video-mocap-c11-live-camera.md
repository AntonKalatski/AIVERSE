# Video mocap (MIMIC) — C11: live camera (REEL CameraCapture)

- Branch: `claude/project-thread-3361bp`, on top of main `15faf360` + the 4.2 flag gate + REEL branch
  `claude/project-thread-y73jso` (`00f9a5de`, draft PR #576, merged in for CameraCapture). Lands after the v4.1.0 tag
  and after REEL V3: squash only after REEL is in main (the squash diff must then hold only the mocap files).
- Evidence: `docs/evidence/video-mocap-c11-live-linux.json` (branch), `docs/evidence/video-mocap-c11-merged-linux.json` (merged with main after REEL V3 squash 8956a132).

## What changed

- `engine/animation/capture/LiveCapture.h`: `LiveMocap` (one estimate per newest picture, RGBA or NV12, display
  rotation; causal One Euro output per joint with the image-track pixel-to-metre speed scale; recording keeps the raw
  estimates and starts at its first picture) and `pumpCamera(CameraCapture&, LiveMocap&)` (never blocks). Catalog row
  `animation.capture_live` (exempt: streaming control; One Euro is `animation.capture_one_euro`).
- Op `mocap_record_camera` (MocapOps.cpp): device from `camera_list`, empty = first camera, `file:<video>` replays a
  project clip as a camera; `seconds` (0, 60], width/height/fps wish, `rotation`, estimator + options; writes an
  image-space capture with meta origin `camera`. Studio allowlist group `video_mocap` += `mocap_record_camera`.
- Studio panel: new "Engine camera" section (Find cameras via `camera_list`, first camera / a listed one / a project
  video as a camera, seconds, capture name, Record).
- Docs: `docs/video-mocap.md` (op row, "Live camera in a game"), area doc, skill section.

## Tests (Linux container)

- `animation_video_mocap_estimate`: file camera over the test MJPEG clip (>= 8 live pictures all with a person, picture
  size, newest pelvis on the clip path within 6 px, recorded track); deterministic One Euro: 3 px jitter
  3.35 -> 0.95 px, recording from its start with raw estimates.
- `animation_video_mocap_ops`: `mocap_record_camera` errors (seconds 0, no model, path outside the project, existing
  name), a real recording from `file:video/clip.mov` with the test SimCC graph (written by
  `aiverse_video_mocap_estimate_tests --write-model`, new 4th test argument): 9 pictures, 9 with a person; stored
  orientation 96x64, `rotation: 90` gives 64x96.
- Web Studio: `npx tsc --noEmit` clean, `tests/videoMocap.test.mjs` 7 pass. Panel section not captured yet.

Not run: AVFoundation / Camera2 / V4L2 devices (no camera in the container), native Studio.

## Next

Mac run of RTMPose (coordinator, SHA b7febba8 steps) and, with it, a real webcam through `mocap_record_camera`.
