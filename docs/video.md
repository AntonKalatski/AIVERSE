# REEL: video in the engine and clip recording (4.2.0)

REEL plays video inside the engine (video textures, in-world screens, full-screen clips with synced sound)
and records gameplay to an MP4 file with one button. It is shared engine code under `engine/video/`; games
only reference video files and components, and there is no game-specific code in it.

Status: planned for release 4.2.0. Stages V1 (core) and V2 (playback in games, Studio window) are in main; see the stage table below.

## What exists and what REEL reuses

| Need | Reused owner |
|---|---|
| Frame capture of the presented image | `gfx::Device::captureNextFrameTagged` (editor screenshots, MCP), LENS capture (`engine/render/CameraExr.h`, `CameraPng.h`) |
| Texture upload and residency | `gfx::Device::updateTexture`, render texture streaming (`engine/gfx/TextureStreaming.h`) |
| Sound of a video, recorded game sound | `engine/audio/AudioMixer.h` (buses, ducking), miniaudio device output |
| Recording key, skip-cutscene key | InputFlow actions in their own owner-scoped context (`docs/enhanced-input.md`) |
| Packaging the platform codec glue | `aiversebuild` platform targets; the codec backends link only the system frameworks below |
| GPU twins | `engine/spatial/GpuComputeKernel.h` (one shader body for Vulkan, GLES and Metal), `engine/compute/ComputeTwinCatalog.h` |

Before REEL there was no decoder or encoder in the engine: LENS writes EXR/PNG sequences only.

## Codecs: platform first

REEL never bundles a patent-encumbered codec library. Compressed video goes through the system codec of each
platform; the engine owns only the container, timing, color conversion and the glue.

| Platform | Decode | Encode |
|---|---|---|
| macOS, iOS | VideoToolbox (H.264, HEVC), AudioToolbox (AAC) | VideoToolbox H.264, AudioToolbox AAC |
| Android | NDK `AMediaCodec` (H.264, HEVC, VP9 where present) | `AMediaCodec` H.264 + AAC |
| Windows | Media Foundation (H.264, HEVC with the OS extension) | Media Foundation H.264 + AAC |
| Web | WebCodecs `VideoDecoder`, `<video>` element as fallback | WebCodecs `VideoEncoder`, `MediaRecorder` fallback |
| Linux, headless, tests | built-in Motion-JPEG + PCM (portable, license-free) | built-in Motion-JPEG + PCM |

The built-in Motion-JPEG/PCM codec is the reference path that runs everywhere (CI, Linux servers,
deterministic tests). Files it writes are `.mov` (QuickTime brand) because players read Motion-JPEG and PCM
there reliably; platform H.264/AAC recordings are `.mp4`.

## Architecture

- `engine/video/Mp4.h` — ISO BMFF (MP4/MOV) container: demuxer (tracks, sample tables, sync samples, edit
  timing, `avcC`/`hvcC`/`esds` codec config) and muxer (fast-start `moov`, interleaved `mdat`). Pure C++, no
  platform code, fuzz-safe bounds checks.
- `engine/video/VideoCodec.h` — `VideoDecoder` / `VideoEncoder` / `AudioTrackCodec` interfaces and a codec
  registry that picks the platform backend, then the built-in one.
- `engine/video/VideoColor.h` — YUV (BT.601 / BT.709, limited / full range, I420 / NV12) to RGBA and RGBA to
  NV12, the CPU reference; `engine/video/GpuVideoColor.h` is its GPU twin (BitExact: integer arithmetic on both sides).
- `engine/video/VideoClock.h` — media clock and frame selection: audio-master sync when the clip has sound,
  game-time master otherwise; late-frame drop, loop, rate, seek to the previous sync sample.
- `engine/video/VideoPlayer.h` — ECS components `VideoSource`, `VideoPlayback` and `VideoScreen` (bind a video
  texture to a material slot of an entity). Playback state is presentation, not authoritative simulation; it is
  saved with the scene and replicated as play/pause/seek events only.
- `engine/video/VideoFrameReader.h` — CPU frame access for tools and analysis (for example motion capture from
  video): open a file, read frames in order or at a time as RGBA8 or NV12 with their timestamps. Built on the
  demuxer and the codec registry; no GPU needed.
- `engine/video/CodecConfig.h` (V3) — what every platform decoder needs from the container: `avcC`/`hvcC`
  parameter sets, length-prefixed ↔ Annex B, keyframe NAL types, H.264/HEVC SPS (size, level, bit depth, VUI
  colour → `YuvColorSpace`), AAC AudioSpecificConfig and its esds cookie, RFC 6381 codec strings.
- `engine/video/VideoCodecPlatform.h` (V3) — the platform backends (`apple/`, `android/`, `windows/`, `web/`) and
  the plane copies they share (NV12/NV21, P010, I420, YUYV with strides).
- `engine/video/CameraCapture.h` (V3) — live camera frames (webcam, phone camera) through the same frame type:
  AVCaptureSession (macOS/iOS), NDK Camera2 (Android), V4L2 (Linux), `getUserMedia` (web), and a file camera
  that plays a clip in real time. Permission: `engine/platform/CameraPermission.h`.
- `engine/video/ClipRecorder.h` — one-button recording: presented frame capture, GPU RGBA→NV12, async readback,
  encoder worker thread, game sound tap from the mixer, MP4 muxing; optional instant replay (last N seconds kept
  as encoded samples from a sync frame).

Surfaces for every applicable part: native API (headers above), MCP operations (`video_*`, `clip_*`), Studio
panel `video` (preview, play/pause/seek, record button, recordings list), skill `aiverse-video`.

## GPU twins and exemptions

| Algorithm | Twin | Check |
|---|---|---|
| `video.yuv_to_rgb` (I420 / NV12 → RGBA8) | `engine/video/GpuVideoColor.h` | BitExact (integer arithmetic on both sides) |
| `video.rgb_to_nv12` (RGBA8 → NV12 for encoders) | `engine/video/GpuVideoColor.h` | BitExact (integer arithmetic on both sides) |

`GPU-TWIN: exempt` — container parsing and muxing (control and I/O), the media clock (control), and the
built-in Motion-JPEG/PCM codec: it is the portable reference and test path, while production compression runs in
the platform hardware codecs listed above, so there is no engine algorithm to port. Stage V3: codec configuration
parsing (`video.codec_config`, `CodecConfig.h`; control), the platform decoders with their plane copies
(`video.platform_codecs`, `VideoCodecPlatform.h` and `apple/`, `android/`, `windows/`, `web/`; system codec I/O)
and camera capture (`video.camera_capture`, `CameraCapture.h` and its backends; device I/O). Their frames go
through the colour twins like any other.

## Stages

| Stage | Content | State |
|---|---|---|
| V0 | Plan, roadmap items for 4.2.0, feature manifest, site | done |
| V1 | Core: MP4/MOV demux + mux, color conversion + GPU twin, built-in Motion-JPEG/PCM codec, media clock, CPU `VideoFrameReader`; tests on Linux | done |
| V2 | Video textures: ECS components and system, texture upload, sound of a video into the mixer, in-world screens; MCP, Studio panel, skill | done on Linux: player, texture, sound voice, ECS system, per-entity screens in the game client, map `components.VideoSource`, MCP `video_*`, Studio window Video, skill, demo `demos/video-screen`; Mac/Android/web runs pending |
| V3 | Platform decoders: VideoToolbox, AMediaCodec, Media Foundation, WebCodecs; live camera capture (`CameraCapture`) | code done for every platform. Run here: shared H.264/HEVC/AAC front against ffprobe/ffmpeg (11 clips), camera API + file camera + MJPEG fix-up, MCP `camera_*`; in headless Chromium WebCodecs (45 H.264 pictures with B-frames, min PSNR 43.3 dB) and the web camera (fake device). Pending device runs: VideoToolbox/AudioToolbox and AVFoundation on the Mac, MediaCodec and Camera2 on a phone, a real V4L2 webcam, Media Foundation (off by default until then); AAC sound on the web |
| V4 | Clip recording: one-button record (InputFlow action, Studio button, MCP), GPU NV12 + async readback, platform H.264/AAC encoders, built-in fallback | planned |
| V5 | Instant replay (last N seconds), full-screen skippable clips, devlog with frames, web demo | planned |

Mac, Android and Windows codec backends are verified on real devices before the feature is called ready; Linux
results do not stand in for them.

## Platform decoders and cameras (stage V3)

`createVideoDecoder(track)` now tries the system codec first: `videotoolbox` (macOS/iOS, also AAC through
AudioToolbox), `mediacodec` (Android, H.264/HEVC/AAC), `webcodecs` (browsers, H.264/HEVC), `mediafoundation`
(Windows, CMake `-DAIVERSE_VIDEO_MEDIA_FOUNDATION=ON`, off until its device check), then the built-in
Motion-JPEG/PCM. `-DAIVERSE_VIDEO_PLATFORM_CODECS=OFF` keeps only the built-in one. Nothing changes for callers:
`VideoFrameReader`, `VideoPlayer` and the game's screens play H.264 files where the platform can.

The web decoder is asynchronous: pictures come between browser frames. `VideoFrameReader::next` then returns
false with `waiting()` true, and `VideoPlayer` simply asks again next frame. The browser converts colour itself
(close to, not bit-exact with, `VideoColor.h`), and an untagged SD clip is shown as BT.709 by browsers but BT.601
by the engine: tag clips (`-colorspace bt709`) when the colour must match everywhere. AAC sound on the web is
not decoded yet (use PCM sound in web clips).

Cameras:

```cpp
using namespace aiverse;
if (platform::camera::permission() == platform::camera::Permission::Unknown) platform::camera::request();
video::CameraCapture cam;
if (cam.open({.device = "", .width = 1280, .height = 720, .fps = 30}, &err)) {   // "" = first camera, front first
    video::VideoFrame f;
    if (cam.latest(f)) { f.makeRgba(); /* use f.rgba, f.width x f.height */ }   // newest picture, never blocks
}
```

Device ids name their backend: `avfoundation:<id>`, `camera2:<id>`, `v4l2:/dev/video0`, `web:<deviceId>`, and
`file:<video>` for a clip played as a camera (tests, agents without a webcam, mocap from footage as if live).
`listCameras()` lists them with facing and modes. Ask for permission first: game.json `"camera": true` (or
`{"enabled": true, "cameraReason": "..."}`) makes aiversebuild add `android.permission.CAMERA` to the manifest
and `NSCameraUsageDescription` to Info.plist; desktops report Granted; browsers ask on the first `getUserMedia`
(https or localhost only), and a refusal shows as `cam.error()`.

MCP: `camera_list`, `camera_grab` (a picture as base64 PNG, optional `out` PNG). Studio: the **Video** window has
a Camera part (pick a camera or the selected video, Take picture, Save).

Checks: CTest `video_codec_config`, `video_codec_interop` (needs ffmpeg + libx264), `video_camera`, `video_ops`;
browsers: `tests/video/web/decode_probe.sh` and `tests/video/web/camera_probe.sh` (need emsdk, node, Playwright).

## Using it (stage V2)

An entity plays a video with two components (`engine/video/VideoComponents.h`):

```cpp
world.add<video::VideoSource>(e, {.path = "videos/intro.mp4", .loop = true});
world.add<video::VideoPlayback>(e);          // autoplay starts it; write playing / positionUs + ++seekSerial
```

`video::VideoSystem::update(world, dtUs, host)` runs once per presented frame on the presentation side. It opens
the file through `host.resolve`, keeps a `VideoPlayer` (decode-ahead worker), uploads the current picture into a
`VideoTexture` (`host.device`), and plays the clip's sound as a voice of `host.audio` on the Voice bus
(`AudioEngine::playClip`, positional when `VideoSource::positional` and `host.position` give a place). While the
sound plays, its voice time is the clock, so the picture follows what is heard; otherwise game time drives it.
`host.audioClock = false` makes game time the clock even while the sound plays. The game client sets it, with
`host.threaded = false`, in capture runs (`AIVERSE_EXIT_AFTER_FRAMES`). On Linux and Windows frames advance by a
fixed 1/60 s there, but the audio device (also the null device of CI) plays in real time, so the voice time at
frame N would depend on how fast the machine renders. Picture and sound are not in sync in such runs. Android also
reads the variable but keeps its real-time frame clock; there the picture follows that clock.
`host.open` (optional) opens a content path as bytes instead (packaged games: `BufferSource`).
`VideoSystem::texture(e)` is the texture to sample; `bindVideoScreen(model, material, tex, w, h)`
(`VideoScreen.h`) puts it on a model material as base colour and emission (an in-world display, every instance
of the model). For one entity among many that share a model, `GameView::setEntityScreen(entity, material, tex,
w, h, glow)` keeps a per-entity copy of the materials instead.

In a game nothing needs code: give a placed entity a `VideoSource` in the map and the game client
(`apps/client/ClientVideo.cpp`) plays it, with sound at the entity when `positional` is set and the picture on
material `screenMaterial` of the entity's model:

```json
{"type": "screen", "pos": [6, 6], "components": {"VideoSource": {
  "path": "videos/intro.mov", "loop": true, "positional": true, "volume": 1, "rate": 1, "screenMaterial": 1, "glow": 1.2}}}
```

Only `path` is required (`engine/video/VideoSourceDocument.h` reads and writes this form). Loose files stream from
disk; packaged content is read through the content reader. The web build decodes on the frame thread (no
workers). Demo: `demos/video-screen` (two screens, one clip, one muted at half speed).

Persistence: `registerVideoComponents` registers `aiverse.video.source` v2 (v2 adds `screenMaterial`, `glowPermille`) and `aiverse.video.playback` v1.
Playback state is presentation: gameplay never reads the position; multiplayer replicates play/pause/seek only.

MCP: `video_codecs`, `video_info`, `video_frame` (picture at a time as PNG), `video_preview` (picture as base64
PNG, no file), `video_list` (video files of the game), `camera_list`, `camera_grab` (V3). Skill: `skills/visuals/aiverse-video`.

Studio: the **Video** window (Window menu, Look workspace; `apps/studio-web/src/panels/VideoPanel.tsx`) lists the
game's videos, shows what is inside (codecs, size, fps, rotation, sound) and whether this build plays them,
scrubs and previews the pictures, and saves a frame as PNG under `captures/`.
