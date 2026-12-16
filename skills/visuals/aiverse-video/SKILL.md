---
name: aiverse-video
description: Play video in an AIVERSE game or tool - video textures, in-world screens and clips with synced sound (REEL), H.264/HEVC/AAC through the platform codecs, live webcam / phone camera frames (CameraCapture), read video frames on the CPU (analysis, motion capture), inspect MP4/MOV files and grab pictures through MCP, record gameplay clips to MP4/MOV with one button (Clip.Record, ClipRecorder) or MCP clip_record, instant replay of the last seconds (Clip.SaveReplay), full-screen skippable intros and cutscenes (VideoFullscreen, game.json intro, Lua game.playVideo).
---

# Video (REEL)

Guide and stage state: `docs/video.md`. Code: `engine/video/`. GPU twins: `docs/compute-gpu.md` (Video color conversion).

## Which API

| Need | Use |
|---|---|
| A video on a surface / screen / full screen in a game | ECS `VideoSource` + `VideoPlayback` on an entity (`engine/video/VideoComponents.h`), driven by `VideoSystem` (`VideoSystem.h`): it owns the player, the texture (`VideoSystem::texture(entity)`) and the sound voice |
| A screen in a game map, no code | the placed entity's `components.VideoSource` in the map: `{"path": "videos/x.mov", "loop": true, "positional": true, "screenMaterial": 1}` (`VideoSourceDocument.h`); the game client plays it (`apps/client/ClientVideo.cpp`). Example: `demos/video-screen` |
| One entity's screen among many sharing a model | `GameView::setEntityScreen(entity, material, tex, w, h, glow)` (per-entity material copy); `bindVideoScreen` changes the model for every instance |
| Your own playback loop (tool, custom renderer) | `VideoPlayer` (`VideoPlayer.h`) + `VideoTexture` (`VideoTexture.h`) + `makeVideoClip` / `AudioEngine::playClip` (`VideoAudio.h`) |
| Frames on the CPU (analysis, ML, motion capture) | `VideoFrameReader` (`VideoFrameReader.h`): `open`, `next(frame)` in presentation order (RGBA8), `seek(us)`, `nextAudio` |
| Write an MP4/MOV yourself | `MovieWriter` (`Mp4.h`) with encoders from `createVideoEncoder` / `createAudioEncoder` (`VideoCodec.h`) |
| YUV <-> RGB | `VideoColor.h` (CPU reference) and `GpuVideoColor.h` (bit-exact GPU twin) |
| Live camera (webcam, phone front/back camera) | `CameraCapture` (`CameraCapture.h`): `open({.device, .width, .height, .fps})`, `latest(frame)` each frame (newest only, never blocks); ask `platform::camera::permission()` / `request()` first (`engine/platform/CameraPermission.h`) and set game.json `"camera": true` |
| A clip as a camera (tests, agents, mocap from footage as if live) | `CameraCapture` with `.device = "file:videos/x.mov"` (real-time playback, loops) |
| H.264 / HEVC parameter sets, Annex B, SPS, AAC config | `CodecConfig.h` (shared by every platform backend) |
| Record what a running game shows and plays | `ClipCapture` (`ClipCapture.h`): `start(cfg, &audio)`, `frame(device, us)` inside the gfx frame, `stop(&status)`; the game client already has it (`Clip.Record`, F6, `apps/client/ClientClip.h`; game.json `"clips"`) |
| Record pictures/sound from your own source (offscreen renderer, tool) | `ClipRecorder` (`ClipRecorder.h`): `pushFrame(w, h, rgba, us)` / `pushFrame(VideoFrame)`, `pushSound(interleaved)`, `stop` |
| Save the last N seconds after something happened (instant replay) | game.json `"clips": {"replaySeconds": 30}`; the player presses `Clip.SaveReplay` (F5). Native: `ClipConfig::replaySeconds` + `ClipCapture::saveReplay(path)` / `replayStatus()` |
| Intro or cutscene over the whole screen, skippable | game.json `"intro": {"video", "skippable", "fit"}` (before the menu); Lua `game.playVideo(path, {skippable, fit})`, then `game.on("video_ended", fn)`; native: `VideoFullscreen` on a `VideoSource` entity, drawn by `VideoOverlay` (`VideoOverlay.h`), skipped by InputFlow `Video.Skip` (`VideoInput.h`) |
| The mixed game sound as PCM | `AudioEngine::outputTap()` + `setOutputTapEnabled(true)` (interleaved stereo ring, `AudioFeed.h`) |

## Rules

1. Playback is presentation, not simulation: never read `VideoPlayback::positionUs` in gameplay logic. Change
   play/pause by writing `playing`, seek by setting `positionUs` and bumping `seekSerial`; multiplayer replicates
   those events only.
2. With sound, the voice's play time is the clock (picture follows what is heard). Rates other than 1000 play
   without sound. Muted or soundless clips follow game time.
3. Codecs are platform-first: VideoToolbox/AudioToolbox (macOS/iOS), MediaCodec (Android), WebCodecs (web, video
   only), Media Foundation (Windows, opt-in until verified). On Linux/headless only the built-in Motion-JPEG + PCM
   decodes: convert test clips with
   `ffmpeg -i in.mp4 -c:v mjpeg -q:v 2 -pix_fmt yuvj420p -c:a pcm_s16le out.mov`. Check with MCP `video_codecs`.
4. Phone videos carry a display rotation (`Track::rotation`, clockwise); apply it when mapping onto a surface.
5. Headless servers and tests: `VideoPlayer::Options::threaded = false` / `VideoSystem::Host::threaded = false`
   decode inside `update()` deterministically.
6. Never add a codec library to the engine; new formats come through the platform backend list in `VideoCodec.cpp`.
7. The web decoder is asynchronous: `VideoFrameReader::next` may return false with `waiting()` true - ask again next
   frame. Tag clips `-colorspace bt709` when colours must match across platforms; web clips use PCM sound.
8. Camera frames are presentation input: never feed them straight into the deterministic simulation.
9. Recording never waits for the encoder: a full queue drops the picture (`ClipStatus::dropped`) and the previous one
   stays longer, so the clip keeps real time. A game drawing fewer frames than the clip's fps (slow or
   throttled window) is not a drop: those slots are counted in `ClipStatus::missed`. Bind recording to InputFlow (`ClipInput.h`), never to a raw key. In
   capture runs (`AIVERSE_EXIT_AFTER_FRAMES`) clips run on game time with `threaded = false`.
10. Clips use the platform H.264/AAC encoders where they exist (.mp4) and fall back by themselves: Motion-JPEG when
    the video encoder refuses, PCM when the AAC encoder refuses or fails (then .mov). Read the result from
    `ClipStatus::videoBackend` / `audioCodec` / `path`, never assume the extension. Pin `ClipConfig::video` /
    `audio` only in byte-exact tests.
11. Replays live in memory only (encoded, keyframe every second) and start at most one second before the asked
    length; saving never blocks the game. Full-screen videos are presentation: the simulation never waits for them,
    skip goes through `Video.Skip` (context `FullscreenVideo`), never a raw key.

## MCP

- `video_codecs` - backends and what they decode/encode.
- `video_info {"path"}` - tracks, codec, size, fps, rotation, duration, decodable (with reason).
- `video_frame {"path", "time_us", "out": "previews/x.png"}` - the picture at a time as PNG (look at a clip).
- `video_preview {"path", "time_us", "max_width"}` - the picture as base64 PNG without writing a file.
- `video_list` - video files (.mp4/.mov/.m4v) in the open game.
- `camera_list` - cameras of the machine (id, name, facing, modes) and the camera backends of the build.
- `camera_grab {"device", "width", "height", "fps", "wait_ms", "max_width", "out"}` - one picture from a camera (or
  `"file:<video>"`) as base64 PNG, optionally written to `out`.
- `clip_record {"seconds", "map", "width", "height", "fps", "out", "replay_seconds"}` - runs the game client and records a clip into
  `captures/clips/` (with `replay_seconds`: keeps a replay of that length and saves it at `seconds`); returns length, size, codec, frames, a middle picture and the client log (needs a display).
- `clip_list` - clips in `captures/clips/`, newest first.

## Studio

Window **Video** (Look workspace): file list, contents and whether this build plays them, scrub/preview, save frame;
Camera part: pick a camera (or the selected video), Take picture, Save; Record a clip part: seconds, map, Replay (seconds kept), Record
(the new clip is selected in the file list).
