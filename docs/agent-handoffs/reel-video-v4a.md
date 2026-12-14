# REEL V4a handoff: one-button clip recording (4.2.0)

Branch `claude/project-thread-y73jso`. Stage commit 61f195f1 (code, tests, docs); this handoff, the manifest, the
devlog entry and the evidence follow in the next commit. Landed in main as one squash.

## What landed
- `engine/video/ClipRecorder.h/.cpp`: pictures (RGBA8 or NV12) + interleaved sound in, one MP4/MOV out. Encoder
  worker thread (or `pump()` without threads), pictures written one behind (duration = time to the next one),
  dropped pictures when the queue is full (real time kept), sound before the first picture dropped and missing
  sound padded with silence, halving to fit `maxWidth x maxHeight` (built-in codec: 1280x720), even sizes.
- `engine/video/ClipCapture.h`: host glue, presented frames via `Device::captureNextFrame` (one request in flight),
  sound via `AudioEngine::outputTap()` / `setOutputTapEnabled` (new; whole stereo periods only).
- `engine/video/ClipInput.h`: InputFlow action `Clip.Record` (context `Clips`, default F6).
- `VideoEncoder::inputLayout / inFlight / collect`, `AudioEncoder::inFlight / collect` (for V4b platform encoders).
- GPU twin `video.rgba_halve` in `GpuVideoColor.h` (BitExact, fixture `tests/render/compute_gpu_video_fixture.h`);
  catalog rows `video.rgba_halve`, `video.clip_recorder` (exempt).
- Game client `apps/client/ClientClip.h/.cpp`: game.json `"clips"` (false / object), saves to
  `userDataDir()/clips/clip_<date>_<time>.mov`, messages `clip.recording/saved/failed` in all 9 engine languages,
  env `AIVERSE_CLIP`, `AIVERSE_CLIP_SECONDS`, `AIVERSE_CLIP_FPS`, `AIVERSE_CLIP_WAIT_MATCH`, `AIVERSE_CLIP_QUIT`.
  Capture runs (`AIVERSE_EXIT_AFTER_FRAMES`) use game time and `threaded = false`; the last capture frame is left
  to the platform screenshot.
- MCP `clip_record` / `clip_list` (`apps/editor/core/VideoOps.cpp`, uses new `runGameClient` in `UiOps.h`), Studio
  tools group `video`, Studio Video window part "Record a clip" (also fixed: a scrub during a loading preview was
  lost).
- docs/video.md "Clip recording (stage V4)", docs/compute-gpu.md, skill aiverse-video.

## Evidence (real runs)
`docs/evidence/reel-video-v4a-linux.json` (sha 61f195f1, exit 0):
- `video_clip`: flash and click land at 1.000 s / 1.000 s, and at 0.500 s with pictures starting 0.5 s late;
  threaded and unthreaded clips carry identical pictures and sound; 6 of 60 taken with a queue of one, clip still 2 s.
- `video_core`, `video_player`, `video_camera`, `video_ops`.
- `video_clip_ops`: the real AiverseGame on a copy of demos/video-screen, map 0: 45 pictures 480x270, ffprobe mjpeg + pcm.
- `compute_gpu_vulkan` (lavapipe): video colour + halving bit-identical, all twins PASS.
- MCP audit, twin catalog (no video findings), genre, numeric, i18n check (0 errors), studio-web typecheck + test:dock 96.

Also run by hand (not in the evidence file):
- Real-time F6 in AiverseGame under Xvfb with the null audio backend: 160 pictures, 7.92 s, sound -36.6 dB mean,
  both tracks 7.92 s (frames in `docs/evidence/reel-video/clip-f6-frames.png`).
- Studio panel capture against real aiversemcp + AiverseGame (`docs/evidence/reel-video/studio-record-clip.png`).
- emcc and MinGW `-Werror` compile of `ClipRecorder.cpp` and `ClientClip.cpp`.

## Known limits
- `captureNextFrame` on Vulkan waits for the frame's GPU work (one stall per picture); GL/Metal deliver later.
  An asynchronous presented-frame readback belongs to the render owner.
- Built-in Motion-JPEG + PCM everywhere until V4b.
- `compute_twin_catalog` on main fails on `engine/game/FogMemory.cpp` (another thread); REEL files have no findings.

## Next step
V4b: platform H.264/AAC encoders (VideoToolbox, MediaCodec, Media Foundation opt-in, WebCodecs VideoEncoder +
AudioEncoder), checked in headless Chromium here; Mac/phone runs via coordinator. Then V5 (instant replay,
full-screen skippable clips, web demo).
