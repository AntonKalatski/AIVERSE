# Video mocap (MIMIC) — stage C9 handoff: Studio panel

- Branch: `claude/project-thread-3361bp` (restarted from main after C8), stage commit + main merge `5385f5f6`. Evidence:
  `docs/evidence/video-mocap-c9-merged-linux.json`; panel captures in `docs/evidence/video-mocap-c9/`.
- Area rules: [docs/agents/motionweave.md](../agents/motionweave.md) section "Video mocap (MIMIC)".

## What changed

- Studio panel `video_mocap` (`apps/studio-web/src/panels/VideoMocapPanel.tsx`, `.css`, pure helpers
  `videoMocapModel.ts`), registered in `nestedDock.ts` (gated: shown only when `studio.ops {panel:"video_mocap"}` lists
  operations, so builds without `AIVERSE_VIDEO_MOCAP` hide it), `windowGroups.ts` (animation), `StudioPanelRenderer.tsx`.
  Native allowlist group `video_mocap` in `apps/studio-native/StudioTools.h`; `mocap_estimators`, `mocap_frame`,
  `mocap_estimate_picture` are read-only (no undo step).
- Panel: capture chips; import file / estimate video (project ONNX model + layout preset); video picture under the
  skeleton overlay (bones and joints coloured by confidence, image captures mapped back onto the picture, world captures
  as a front view); per-joint confidence now and share of frames; transport; timeline lanes on the shared
  `SequencerTimeline` (left / right foot planted, no person, few joints; clicking a range jumps there); Clean up with
  reports; Put on a model (model, clip, root motion, Motion Director sequence, dry run / write, roles not driven);
  Webcam: `getUserMedia` after a button press, 320 px JPEG pictures to `mocap_estimate_picture` (session keeps
  tracking), record and save as a capture via `mocap_import document`.
- New operations: `mocap_frame` (REEL picture at a time, display rotation, scaled PNG data URL),
  `mocap_estimate_picture` (PNG/JPEG base64, at most 4 cached estimator sessions, 8 MiB cap, returns 26 capture joints
  and the raw landmarks; writes nothing). `mocap_get contacts:true` adds planted-foot flags (engine contact detection).
  `mocap_import document` takes an inline keypoint document. `mocap_solve` refuses a capture with nothing to drive
  instead of writing an empty clip.

## Test evidence (Linux container)

- `animation_video_mocap_ops` (flag ON) now also covers: contact flags, inline webcam document, picture estimation
  input errors, `mocap_frame` on a REEL Motion-JPEG clip with 90° rotation (display size, scaling, path errors),
  upper-body capture (arms driven, no root translation) and a head-and-shoulders capture refused.
- Node: `apps/studio-web/tests/videoMocap.test.mjs` (lanes, projection, recording document, gating) in `test:dock`
  (86 pass); `npx tsc --noEmit` clean. `tools/studio` unittests: the same 3 failures as on main, none new.
- StudioTools.h compiled in a small program (allowlist + read-only lookups).
- Captures: Chromium (Playwright) with a bridge shim forwarding `studio.op` to the real `aiverse_modeling` CLI on a demo
  project: MediaPipe sidecar keypoints of the repository's VIVID turn clip (167 of 168 frames with a person),
  converted to Motion-JPEG for REEL. `panel-video-overlay.jpg` (picture + overlay), `panel-world-solve.jpg` (3D capture,
  lanes, the "nothing to solve" message for head-and-shoulders footage).

Not run: native macOS WebView, a real webcam, a real RTMPose ONNX model in the panel (the estimator path is the C7
code). No full-body sample footage in the repository; the C10 demo needs one (external hosts such as Wikimedia are
blocked in this container).

## Next

C10: docs page, examples, full-body sample capture, devlog entry with frames + site publish, web demo, flag ON for 4.2.0.

Guard note: check_layers fails on main because `engine/voice` has no tier in `tools/layers/engine_tiers.json` (voice chat
thread); the evidence command checks that no mocap file appears in its problems.
