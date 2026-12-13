# reel-video — stage V2b handoff (game client, map component, Studio window, demo)

Owner: render. Branch: claude/project-thread-y73jso. Tested SHA: see docs/evidence/reel-video-v2b-linux.json.

## What landed
- Game client (apps/client/ClientVideo.cpp, GameClient.h/.cpp): one VideoSystem over the simulation World, run
  before the view records its draws. Content opens through `Host::open` (loose file under the content root streams
  from disk, else `platform::readContentFile` into a `BufferSource`); positional sound from the scene object's
  position; web build decodes on the frame thread. Released in `GameClient::shutdown` before audio and the device.
- Per-entity screens (engine/view/game GameView::setEntityScreen / clearEntityScreen): a borrowed runtime image
  per entity (`#video/entity/<packed>`) on the shared model and a per-entity material copy, so other entities of
  the type keep their picture. VideoScreen.h split into videoScreenImage / applyVideoScreen / bindVideoScreen.
- Map authoring: `components.VideoSource` on a placed entity (engine/video/VideoSourceDocument.h; read by
  engine/game/GameCore.cpp, which registers the persistent components when a map uses them). VideoSource schema v2
  adds `screenMaterial`, `glowPermille` (v1 was never persisted outside tests).
- VideoSystem: the voice is the clock only when the mixer runs (`AudioEngine::running()`), and a voice whose time
  stands still for 0.5 s of game time stops being the clock (found in the demo: with audio off the picture froze).
- MCP: video_preview (base64 PNG; the MCP layer turns it into an image block) and video_list. tools/mcp/
  workspace_stdio.py now reads image + text results.
- Studio: window Video (apps/studio-web/src/panels/VideoPanel.tsx/.css; registered in StudioTools.h, nestedDock,
  windowGroups render, workspace Look, on-demand list in tests/nested-dock.mjs).
- Demo demos/video-screen: two screens (glTF frame + screen material), 4 s Motion-JPEG/PCM clip from ffmpeg
  mandelbrot/sine; left positional with sound, right muted at half speed.
- Devlog entry 2026-12-13-reel-video-screens with three frames (docs/evidence/reel-video/).

## Tests (Linux x86-64)
Evidence: docs/evidence/reel-video-v2b-linux.json.
- video_player adds: VideoSource document read/write/refusals, `Host::open` with a BufferSource, missing file ->
  instance error, stalled mixer (offline engine never rendered: picture still advances), schema v2 round trip.
- video_ops adds video_preview (48x32 PNG at 100 ms) and video_list.
- tests/video/video_demo_frames.py (ctest video_demo_frames, evidence reel-video-v2b-demo-linux): AiverseGame Release, Vulkan lavapipe under Xvfb, `AIVERSE_AUDIO=null`: both demo screens play; frames 150 and 330
  differ per speed; `AIVERSE_AUDIO_CAPTURE` mix has the clip's tone (RMS ~577 of 32767 per 0.5 s window).
- Studio window: real VideoPanel in Vite against a local shim that forwards `studio.op` to aiversemcp (file list,
  info, scrub to 2.5 s, Save frame wrote captures/videos_reel-demo_2500000.png, Play advanced). npm typecheck and
  test:web pass. tools/studio unittest: 3 failures identical on main without this change.
- compute_twin_catalog, genre_free_engine, numeric_mode_debt pass on the merged tree.
NOT RUN: native macOS Studio (WKWebView), Mac/Windows/Android/iOS/web builds, Metal/GLES, Studio inspector for
VideoSource.

## Next (V3)
Platform decoders (VideoToolbox, AMediaCodec, Media Foundation, WebCodecs / `<video>`) behind the backend list in
VideoCodec.cpp, and CameraCapture; tell the video mocap thread when they land. Then V4 recording.

## Follow-up: video_core timeout on the Mac gate (2026-12-13)
Mac gate (Debug, Rosetta) hit the 120 s limit in video_core (117 s). Cause: testHostileInput's corrupted files made
readMovie reserve up to 50M Sample records and readSample allocate up to 4 GB before failing (Linux -O0: 10.7 s,
almost all page-zeroing). Fix in engine/video/Mp4.cpp: a constant-size sample table may not describe more bytes than
the file, every sample must lie inside the file, reserve is capped, and readSample checks bounds before allocating.
Test added for both. testHostileInput now 0.09 s at -O0 (whole test 0.12 s); timeout raised to 300 s for margin.
Linux: video_core (Release, -O0, ASan/UBSan), video_player, video_ffmpeg_interop pass. Mac gate rerun pending.
