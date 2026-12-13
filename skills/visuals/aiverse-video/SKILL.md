---
name: aiverse-video
description: Play video in an AIVERSE game or tool - video textures, in-world screens and clips with synced sound (REEL), read video frames on the CPU (analysis, motion capture), inspect MP4/MOV files and grab pictures through MCP; gameplay recording to MP4 is the REEL clip-recording stage.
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

## Rules

1. Playback is presentation, not simulation: never read `VideoPlayback::positionUs` in gameplay logic. Change
   play/pause by writing `playing`, seek by setting `positionUs` and bumping `seekSerial`; multiplayer replicates
   those events only.
2. With sound, the voice's play time is the clock (picture follows what is heard). Rates other than 1000 play
   without sound. Muted or soundless clips follow game time.
3. Codecs are platform-first (VideoToolbox, MediaCodec, Media Foundation, WebCodecs, stages V3/V4). Until then and on
   Linux/headless the built-in backend decodes Motion-JPEG + PCM: convert test clips with
   `ffmpeg -i in.mp4 -c:v mjpeg -q:v 2 -pix_fmt yuvj420p -c:a pcm_s16le out.mov`. Check with MCP `video_codecs`.
4. Phone videos carry a display rotation (`Track::rotation`, clockwise); apply it when mapping onto a surface.
5. Headless servers and tests: `VideoPlayer::Options::threaded = false` / `VideoSystem::Host::threaded = false`
   decode inside `update()` deterministically.
6. Never add a codec library to the engine; new formats come through the platform backend list in `VideoCodec.cpp`.

## MCP

- `video_codecs` - backends and what they decode/encode.
- `video_info {"path"}` - tracks, codec, size, fps, rotation, duration, decodable (with reason).
- `video_frame {"path", "time_us", "out": "previews/x.png"}` - the picture at a time as PNG (look at a clip).
- `video_preview {"path", "time_us", "max_width"}` - the picture as base64 PNG without writing a file.
- `video_list` - video files (.mp4/.mov/.m4v) in the open game.

## Studio

Window **Video** (Look workspace): file list, contents and whether this build plays them, scrub/preview, save frame.
