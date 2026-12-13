# REEL: video in the engine and clip recording (4.2.0)

REEL plays video inside the engine (video textures, in-world screens, full-screen clips with synced sound)
and records gameplay to an MP4 file with one button. It is shared engine code under `engine/video/`; games
only reference video files and components, and there is no game-specific code in it.

Status: planned for release 4.2.0. Stage V1 (core) is in main; stage V2 (playback in games) is in progress; see the stage table below.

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
- `engine/video/CameraCapture.h` (V3) — live camera frames (webcam, phone camera) through the same frame type:
  AVCaptureSession, NDK Camera2, Media Foundation, `getUserMedia` on the web.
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
the platform hardware codecs listed above, so there is no engine algorithm to port.

## Stages

| Stage | Content | State |
|---|---|---|
| V0 | Plan, roadmap items for 4.2.0, feature manifest, site | done |
| V1 | Core: MP4/MOV demux + mux, color conversion + GPU twin, built-in Motion-JPEG/PCM codec, media clock, CPU `VideoFrameReader`; tests on Linux | done |
| V2 | Video textures: ECS components and system, texture upload, sound of a video into the mixer, in-world screens; MCP, Studio panel, skill | in progress: player, texture, sound voice, ECS system, screen binding, MCP `video_*`, skill done; Studio panel and client wiring next |
| V3 | Platform decoders: VideoToolbox, AMediaCodec, Media Foundation, WebCodecs / `<video>`; live camera capture (`CameraCapture`) | planned |
| V4 | Clip recording: one-button record (InputFlow action, Studio button, MCP), GPU NV12 + async readback, platform H.264/AAC encoders, built-in fallback | planned |
| V5 | Instant replay (last N seconds), full-screen skippable clips, devlog with frames, web demo | planned |

Mac, Android and Windows codec backends are verified on real devices before the feature is called ready; Linux
results do not stand in for them.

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
`VideoSystem::texture(e)` is the texture to sample; `bindVideoScreen(model, material, tex, w, h)`
(`VideoScreen.h`) puts it on a model material as base colour and emission (an in-world display).

Persistence: `registerVideoComponents` registers `aiverse.video.source` v1 and `aiverse.video.playback` v1.
Playback state is presentation: gameplay never reads the position; multiplayer replicates play/pause/seek only.

MCP: `video_codecs`, `video_info`, `video_frame` (picture at a time as PNG). Skill: `skills/visuals/aiverse-video`.
