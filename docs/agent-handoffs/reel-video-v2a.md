# reel-video — stage V2a handoff (playback runtime, MCP, skill)

Owner: render. Branch: claude/project-thread-y73jso. Tested SHA: 8d5e794e95b7233b5125df74950c3af865341f37.

## What landed
- engine/video/VideoPlayer.h/.cpp: decode-ahead worker (reader under its own mutex, seek generations, loop wrap)
  or deterministic decode in update(); MediaClock with audio or game-time master; late-picture drop; stats.
- VideoTexture.h: one RGBA8_sRGB texture per clip, uploaded only on a new picture.
- VideoAudio.h + AudioEngine::playClip (engine/audio): the clip's sound as an ordinary voice (Voice bus, priority
  100, positional optional); voice time -> heard microseconds -> clock.
- VideoComponents.h: ECS VideoSource / VideoPlayback, Archive io, schemas aiverse.video.source v1 /
  aiverse.video.playback v1 (registerVideoComponents). No float in the persisted bytes (permille ints).
- VideoSystem.h/.cpp (lib aiverse_video_runtime): per-entity player + texture + voice; play/pause/seek(seekSerial),
  live loop/rate/volume, seek-pending guard until the mixer applies a voice seek, release on component removal.
- VideoScreen.h: bindVideoScreen/unbindVideoScreen on a model material (borrowed runtime image, base + emission).
- MCP (apps/editor/core/VideoOps.cpp): video_codecs, video_info, video_frame (PNG), paths confined to the game.
- Skill skills/visuals/aiverse-video (catalog generated), docs/video.md "Using it".

## Tests (Linux x86-64)
Evidence: docs/evidence/reel-video-v2a-linux.json.
- video_player: deterministic timing at 60 Hz, loop x3, seek/jump drop, rate 2x, threaded with seeks while
  decoding, VideoSystem with an offline AudioEngine (picture position within 1 ms of the heard voice time while game
  time runs 10% fast; pause, seek, resume, release), screen binding, persistence round trip and schema registration.
  Threaded player also run under ThreadSanitizer locally (standalone harness, clean).
- video_ops through aiversemcp; audit_registry: registered; video_core and ffmpeg interop still pass.
- Main's numeric_mode_debt currently fails on localization files (not REEL); the evidence checks that no REEL file
  is reported. Main's compute_twin_catalog fails on collab/i18n/XR exempt markers (not REEL).
NOT RUN: Mac/Windows/Android builds, Metal/GLES, real GPU upload (VideoTexture compiles; first real use in V2b).

## Next (V2b)
Client wiring (VideoSystem in the game client frame, host.resolve via content reader, entity position), Studio
panel "video" (preview, play/pause/seek, info), a demo scene with an in-world screen, captures and devlog entry.
