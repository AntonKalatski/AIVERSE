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
- `engine/video/ClipRecorder.h` (V4) — clip recording: pictures and game sound in, one MP4/MOV out. An encoder
  worker thread fits each picture (2x2 halving, even size), converts it for the encoder, encodes and muxes; drops
  pictures when behind instead of stalling the frame. `ClipCapture.h` feeds it from a running host (presented
  frames from `Device::captureNextFrame`, sound from `AudioEngine::outputTap`), `ClipInput.h` is the InputFlow action
  `Clip.Record`. Instant replay (last N seconds kept as encoded samples from a sync frame) follows in V5.

Surfaces for every applicable part: native API (headers above), MCP operations (`video_*`, `clip_*`), Studio
panel `video` (preview, play/pause/seek, record button, recordings list), skill `aiverse-video`.

## GPU twins and exemptions

| Algorithm | Twin | Check |
|---|---|---|
| `video.yuv_to_rgb` (I420 / NV12 → RGBA8) | `engine/video/GpuVideoColor.h` | BitExact (integer arithmetic on both sides) |
| `video.rgb_to_nv12` (RGBA8 → NV12 for encoders) | `engine/video/GpuVideoColor.h` | BitExact (integer arithmetic on both sides) |
| `video.rgba_halve` (RGBA8 → half size, 2x2 box, clip recording) | `engine/video/GpuVideoColor.h` | BitExact (integer arithmetic on both sides) |

`GPU-TWIN: exempt` — container parsing and muxing (control and I/O), the media clock (control), and the
built-in Motion-JPEG/PCM codec: it is the portable reference and test path, while production compression runs in
the platform hardware codecs listed above, so there is no engine algorithm to port. Stage V3: codec configuration
parsing (`video.codec_config`, `CodecConfig.h`; control), the platform decoders with their plane copies
(`video.platform_codecs`, `VideoCodecPlatform.h` and `apple/`, `android/`, `windows/`, `web/`; system codec I/O)
and camera capture (`video.camera_capture`, `CameraCapture.h` and its backends; device I/O). Their frames go
through the colour twins like any other. Stage V4: clip recording (`video.clip_recorder`, `ClipRecorder.h` and
`ClipCapture.h`; queueing, timing, encoder calls and muxing). Its per-pixel steps are the twins `video.rgba_halve`
and `video.rgb_to_nv12`; a picture whose size changed mid-recording (a window resize) is resampled by nearest pixel
on the CPU, a rare path.

## Stages

| Stage | Content | State |
|---|---|---|
| V0 | Plan, roadmap items for 4.2.0, feature manifest, site | done |
| V1 | Core: MP4/MOV demux + mux, color conversion + GPU twin, built-in Motion-JPEG/PCM codec, media clock, CPU `VideoFrameReader`; tests on Linux | done |
| V2 | Video textures: ECS components and system, texture upload, sound of a video into the mixer, in-world screens; MCP, Studio panel, skill | done on Linux: player, texture, sound voice, ECS system, per-entity screens in the game client, map `components.VideoSource`, MCP `video_*`, Studio window Video, skill, demo `demos/video-screen`; Mac/Android/web runs pending |
| V3 | Platform decoders: VideoToolbox, AMediaCodec, Media Foundation, WebCodecs; live camera capture (`CameraCapture`) | code done for every platform. Run here: shared H.264/HEVC/AAC front against ffprobe/ffmpeg (11 clips), camera API + file camera + MJPEG fix-up, MCP `camera_*`; in headless Chromium WebCodecs (45 H.264 pictures with B-frames, min PSNR 43.3 dB) and the web camera (fake device). Pending device runs: VideoToolbox/AudioToolbox and AVFoundation on the Mac, MediaCodec and Camera2 on a phone, a real V4L2 webcam, Media Foundation (off by default until then); AAC sound on the web |
| V4 | Clip recording: one-button record (InputFlow action, Studio button, MCP), platform H.264/AAC encoders, built-in fallback | V4a done on Linux: `ClipRecorder` + `ClipCapture` + mixer output tap, halving twin, `Clip.Record` (F6) in the game client, game.json `"clips"`, MCP `clip_record` / `clip_list`, Studio Video window "Record a clip", built-in Motion-JPEG/PCM .mov. V4b code done: VideoToolbox/AudioToolbox, MediaCodec, WebCodecs, Media Foundation encoders, avcC builder, PCM/Motion-JPEG fallbacks. Run here: web H.264 in headless Chromium (PSNR 33.5 dB, sync at 1.000 s; no AAC encoder there, PCM fallback), MinGW build + link of the Media Foundation encoders. Pending device runs: Mac, Android phone, Windows |
| V5 | Instant replay (last N seconds), full-screen skippable clips, devlog with frames, web demo | done on Linux: replay memory in `ClipRecorder` (`replaySeconds`, `saveReplay`), `Clip.SaveReplay` (F5) in the game client, game.json `clips.replaySeconds`, MCP `clip_record` `replay_seconds`, Studio "Replay"; ECS `VideoFullscreen` + `VideoOverlay` + `Video.Skip`, game.json `"intro"`, Lua `game.playVideo`, event `video_ended`; web demo `demos/video-screen` (checked in headless Chromium: intro, skip, F5/F6 downloads). Pending device runs: Mac, Android phone, Windows |

Mac, Android and Windows codec backends are verified on real devices before the feature is called ready; Linux
results do not stand in for them.

## Instant replay and full-screen video (stage V5)

**Instant replay.** With game.json `"clips": {"replaySeconds": 30}` (0..300; 0 = off) the game client keeps the
encoded last N seconds of every match in memory, never on disk. `Clip.SaveReplay` (default F5, InputFlow context
`Clips`) writes them to `userDataDir()/clips/replay_<date>_<time>.mp4` (`.mov` with the built-in codec) and shows
"Replay saved: <name>"; the game keeps running and the memory keeps filling. Pictures are encoded with a keyframe
every second, so a replay starts at most one second earlier than asked; PCM sound is cut to the exact sample, AAC
from the nearest access unit. The newest sound is still inside an AAC encoder when a replay is saved (~60 ms), so the replay's pictures
end where its sound ends. A manual F6 clip stops the replay while it runs. Native: `ClipConfig::replaySeconds`,
`ClipRecorder::saveReplay(path)` / `ClipCapture::saveReplay(path)` (a job on the encoder thread, returns at once),
`replayStatus()` (`ReplayStatus`: `saved` count, `ok`, `path`, `frames`, `durationUs`, `bytes`, `error`). Tools:
`AIVERSE_CLIP_REPLAY=<seconds>` with `AIVERSE_CLIP=<path>` and `AIVERSE_CLIP_SECONDS` saves the replay at that game
time; MCP `clip_record {"replay_seconds"}`; Studio Video window "Replay". A screenshot run (`AIVERSE_SCREENSHOT`)
keeps no replay from game.json, because the platform owns the frame read-back there. In a browser a saved clip or replay is
handed to the page as a download (the page's file system is out of the player's reach). Key pictures come every
`keyframeInterval` pictures or every second, whichever is first (VideoToolbox, MediaCodec and WebCodecs; Media
Foundation counts pictures only), so a slow game still cuts its replay near the asked length. When the mixer gives no
sound for more than half a second (a browser before the player's first click, a stalled device), the clip gets
silence there so later sound stays in sync, and the last picture stays until the clip stops.

**Full-screen video (intros, cutscenes).** An entity with `VideoSource` + `VideoPlayback` + `VideoFullscreen`
(`{"skippable": true, "fit": "contain"|"cover"}`, schema `aiverse.video.fullscreen` v1, map key
`components.VideoFullscreen`) covers the screen: `VideoOverlay` (`engine/video/VideoOverlay.h`) draws black plus the
picture (letterboxed for `contain`, cropped for `cover`, rotation applied) after the HUD. The newest playing one wins.
While it shows, the game client gives all input to the InputFlow context `FullscreenVideo` (priority 50): `Video.Skip`
(Escape, Space, Enter, click, tap, pad A/Start) ends a skippable video. game.json `"intro": {"video":
"videos/intro.mp4", "skippable": true, "fit": "contain"}` plays once before the menu (env `AIVERSE_INTRO` overrides
it, `AIVERSE_INTRO=off` turns it off). Lua: `game.playVideo("videos/cut.mp4", {skippable = true, fit = "cover"})`,
then the UI event `video_ended {path, skipped}`. Presentation only: the simulation never waits for a video.

## Clip recording (stage V4)

**Player.** `Clip.Record` (default F6; an InputFlow action in its own context `Clips`, rebindable like any other)
starts recording what the player sees and hears; pressing it again saves the clip to
`userDataDir()/clips/clip_<date>_<time>.mp4` (`.mov` with the built-in codec) and shows "Clip saved: <name>". The
action works in menus too, never while a text field has the keyboard. A running clip is saved when the game quits.
game.json:

```json
"clips": {"fps": 30, "maxWidth": 1920, "maxHeight": 1080, "bitrateKbps": 8000, "sound": true}
```

`"clips": false` turns recording off for a game.

**Agents and Studio.** MCP `clip_record` runs the real game client for `seconds` on the start screen or on map
index `map` (recording starts once the match is on screen, after loading) and saves the clip under
`captures/clips/` of the game; it returns the clip's length, size, codec, a
picture from its middle and the client log. `clip_list` lists those clips, newest first. The Studio Video window has
"Record a clip" (seconds, map) and selects the new clip in its file list. Tools set `AIVERSE_CLIP=<path>` (record from
the first frame; with `AIVERSE_CLIP_WAIT_MATCH=1` from the first frame of a match), `AIVERSE_CLIP_SECONDS`,
`AIVERSE_CLIP_FPS`, `AIVERSE_CLIP_QUIT=1` (quit once the clip is saved). In capture runs (`AIVERSE_EXIT_AFTER_FRAMES`) the clip
runs on game time (1/60 s per frame) and encodes in the frame. For an explicit offline clip or replay,
Metal keeps drawables readable and waits for the submitted pixel copy before the next game step.
The wait uses the backend timeout. Interactive recording and standalone screenshots stay asynchronous.
Use `AIVERSE_AUDIO=off` for picture-only runs. Validate `video_clip_ops` with the game client next to
MCP, both with the default drawable acquisition and with `AIVERSE_METAL_LATE_DRAWABLE=1`.

**Native API.**

```cpp
#include "engine/video/ClipCapture.h"
video::ClipCapture clip;
video::ClipConfig cfg;
cfg.path = "clips/run";                          // extension set to .mp4 / .mov
clip.start(cfg, &audioEngine);                     // turns on AudioEngine::outputTap
// every frame, inside the gfx frame:
clip.frame(device, microsecondsSinceStart);       // asks for the presented frame when one is due
video::ClipStatus s;
clip.stop(&s);                                     // s.path, s.frames, s.dropped, s.durationUs, s.bytes
```

`ClipRecorder` alone takes pictures (`pushFrame`, RGBA8 or NV12) and sound (`pushSound`) from any source, for tools
that render offscreen.

**How it keeps time.** Pictures carry times on one recording clock; a picture is taken when it is due for the clip's
fps. The worker writes each picture one behind, so its length is the time to the next picture: a dropped picture
(worker behind, queue of `maxQueuedFrames`) leaves the previous one on screen and the clip stays real time. The first
picture is the start of the clip: sound from before it is dropped, and a clip with less sound than picture (no audio
device, a quiet start) is padded with silence, so both tracks start and end together. Measured: a white flash and a
click handed over at the same instant land at the same clip time (within one picture) also when the pictures start
0.5 s after the sound (tests/video/video_clip_test.cpp).

**Size and codecs.** Pictures larger than the limit are halved (2x2 box, GPU twin `video.rgba_halve`) until they fit,
then cut to even width and height for 4:2:0 encoders. The built-in Motion-JPEG codec runs on one CPU thread, so its
limit is 1280x720; platform H.264 encoders take up to 1920x1080 by default. H.264/HEVC with AAC goes into .mp4;
anything with Motion-JPEG or PCM into .mov.

**Limits now.** Presented frames come from `Device::captureNextFrame`: on Vulkan that waits for the frame's GPU work
(a stall of one frame's GPU time per picture), other backends deliver a frame or two later. A tool that asks for the
same frame (a screenshot) takes the slot for that frame and the clip skips one picture.

**Platform encoders (V4b).** `createVideoEncoder` / `createAudioEncoder` try the system codecs first, in the same
order as the decoders: `videotoolbox` (VTCompressionSession H.264 High, real time, no frame reordering; AAC-LC through
an AudioConverter), `mediacodec` (NDK AMediaCodec "video/avc" with NV12 input, "audio/mp4a-latm" with 16-bit PCM),
`webcodecs` (browser `VideoEncoder` / `AudioEncoder`), `mediafoundation` (the system H.264 and AAC encoder MFTs, with
the Windows decoder behind `-DAIVERSE_VIDEO_MEDIA_FOUNDATION=ON`). Native encoders take NV12 (`inputLayout`), made by
the twin `video.rgb_to_nv12` with BT.709 limited-range tags. SPS/PPS become the avcC (`makeAvcC`, the same bytes x264
writes); Annex B output is rewritten to 4-byte length prefixes (`lengthPrefixedFromAnnexB`). Asynchronous encoders
(VideoToolbox, WebCodecs) hand samples back through `collect()`, and `ClipRecorder` waits for `inFlight()` to reach
zero before closing the file.

Fallbacks keep a clip recording: a platform video encoder that refuses the size or settings is replaced by the
built-in Motion-JPEG (the file starts over as .mov, limit 1280x720); an audio encoder that refuses or fails before
anything was written (a browser without an AAC encoder, such as Chromium builds without proprietary codecs) is
replaced by PCM, the sound it already took becomes silence of the same length, and the clip becomes .mov.
The web asks the browser `isConfigSupported` once at load and skips an encoder it says no to.

Measured in headless Chromium (tests/video/web/encode_probe.sh): H.264 High 320x180, 60 pictures, 2.000 s, min PSNR
33.5 dB against the pictures handed over, flash and click at 1.000 s; Chromium there has no AAC encoder, so the sound is
PCM in .mov (also when the support answer is withheld and the AAC encoder fails at run time). On a Mac, phone or
Windows machine `aiverse_video_clip_test` records with the platform encoders and decodes the clip back with the
platform decoders (60 pictures, PSNR >= 30 dB, flash and click within 10 ms); with only the built-in codecs that
check is skipped. AAC encoders start with priming (encoder delay: 2112 frames with Apple's AudioConverter, which
made the click 44 ms late on the first Mac run); `AudioEncoder::primingFrames()` reports it and the muxer writes an
audio edit list (`elst`, media time = priming) that players, ffmpeg and `VideoFrameReader` honour. Mac run (main
88a54743, before the edit list): videotoolbox/h264 + audiotoolbox/aac, 60 pictures, .mp4, min PSNR 34.2 dB.

Android recording reads the encoder delay if the codec reports one. On Android API 35,
`c2.android.aac.encoder` reported no delay and the recorded click arrived 2048 samples late.
The fallback is limited to this encoder. Other unidentified encoders keep their previous behavior.
The mixer trims the track edit across decoded blocks before delivering PCM to a voice. An instant
replay retains the AAC packet containing the cut and uses an edit to start at the first picture.
The platform regression compares the decoded click and flash in both the file and the mixer,
including a saved replay starting on a click.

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
and `NSCameraUsageDescription` to Info.plist (macOS also `NSCameraUseContinuityCameraDeviceType`, without which an
iPhone as Continuity Camera is not listed; Studio and `aiverse_video_camera_test` carry both keys); desktops report Granted; browsers ask on the first `getUserMedia`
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

### Required device check for one-button MP4 recording

Run the test executable with `--require-mp4` on the target device. The
ordinary test still permits the built-in Motion-JPEG fallback. In strict
mode the clip and rolling replay must each contain H.264 video samples
and AAC audio samples in MP4. The test decodes synthetic pictures and
sound, checks flash and click timing, and rejects a fallback even if the
recorder finished successfully. No capture device is needed. On Windows,
configure with `-DAIVERSE_VIDEO_MEDIA_FOUNDATION=ON` before building
`aiverse_video_clip_test`. Cross-compilation covers linkage only.
