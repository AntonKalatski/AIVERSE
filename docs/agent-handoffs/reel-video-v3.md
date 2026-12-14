# REEL V3 handoff: platform decoders and camera capture (4.2.0)

Branch `claude/project-thread-y73jso`, draft PR #576. Main was frozen until the v4.1.0 tag; land as one squash after it.

## Commits
- d4586807 V3a: `engine/video/CodecConfig.h` (avcC/hvcC, Annex B, SPS + VUI colour, AAC config), `VideoCodecPlatform.h` plane copies, backend slots.
- 94ea55ee V3b: decoders `apple/VideoCodecApple.cpp` (VideoToolbox + AudioToolbox), `android/VideoCodecAndroid.cpp` (AMediaCodec), `windows/VideoCodecWindows.cpp` (Media Foundation, CMake `AIVERSE_VIDEO_MEDIA_FOUNDATION` OFF).
- 09f1898f V3c:
  - `CameraCapture.h` with backends `apple/CameraApple.mm`, `android/CameraAndroid.cpp`, `linux/CameraV4l2.cpp`, `web/CameraWeb.cpp`, and a file camera.
  - `engine/platform/CameraPermission.h` + `camera/` backends, AiverseActivity camera permission, aiversebuild game.json `"camera"`.
  - `web/VideoCodecWeb.cpp` (WebCodecs, asynchronous: `VideoDecoder::inFlight/collect`, `VideoFrameReader::waiting`).
  - Web probes in `tests/video/web/`.
- b4bef438 V3d:
  - MCP `camera_list` / `camera_grab` (`apps/editor/core/VideoOps.cpp`).
  - Camera part in the Studio Video window.
  - docs/video.md, skill, ComputeTwinCatalog rows `video.codec_config`, `video.platform_codecs`, `video.camera_capture`.

## Evidence (real runs)
`docs/evidence/reel-video-v3-linux.json` (sha b4bef438, exit 0). Everything below passed:
- `video_codec_config`
- `video_codec_interop`: 8 H.264 + 3 HEVC clips, SPS/keyframes/Annex B against ffprobe and ffmpeg.
- `video_camera`, `video_core`, `video_player`.
- `video_ops`, including `camera_grab` through the file camera.
- MCP audit, twin catalog, genre, numeric checks.
- studio-web typecheck and test:dock (96 pass).
- Headless Chromium decode probe: 45 H.264 pictures, in order, min PSNR 43.3 dB.
- Headless Chromium camera probe: fake device, 30 frames.

Compile only, not run:
- emcc -Werror for the web files.
- MinGW -Werror for Media Foundation.
- gcc and clang -Werror for the V4L2 camera.

## Not run (next step)
- Mac gate via coordinator: build with the Apple backends and run `video_codec_config`, `video_camera` and `video_ops`. On the Mac, open an H.264/AAC .mp4 through `VideoFrameReader` (`videotoolbox`) and run `aiverse_video_camera_test --grab "" 3` on the built-in camera, which needs camera permission for the terminal.
- Android: CI compile (PR #576), then a phone run of MediaCodec and Camera2 with game.json `"camera": true`.
- A real V4L2 webcam; Media Foundation on Windows (then turn the option on); AAC sound on the web.
- Then V4 (one-button recording) and V5 (instant replay).
