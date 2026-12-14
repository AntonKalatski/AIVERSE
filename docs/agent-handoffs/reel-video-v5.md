# REEL V5 handoff: instant replay, full-screen videos, web demo (4.2.0)

Branch `claude/project-thread-y73jso`. Stage commits e7b6f3dc (V5a instant replay), aace2b3c (V5b full-screen intro
and cutscene videos), 36399c62 (demo intro + replay; screenshot runs keep the read-back slot), the web demo commit
after it, and the merge of main d8576a97. Lands in main as one squash.

## What landed
- Instant replay: `ClipConfig::replaySeconds` keeps encoded pictures/sound in memory (`ClipRecorder`), trimmed to the
  newest key picture that leaves the asked length; `saveReplay(path)` (a job on the encoder thread) writes a separate
  file, `replayStatus()`. Key pictures every second in replay mode (WebCodecs and VideoToolbox also by time).
  Game client: `Clip.SaveReplay` (F5, `ClipInput.h`), game.json `clips.replaySeconds`, env `AIVERSE_CLIP_REPLAY`,
  notice "Replay saved" (`clip.replay` in 9 languages). MCP `clip_record {"replay_seconds"}`, Studio Video "Replay".
- Full-screen videos: ECS `VideoFullscreen` (`skippable`, `fit` contain/cover; map `components.VideoFullscreen`),
  `VideoOverlay.h` (draw after the HUD), `VideoInput.h` (InputFlow `Video.Skip`, context `FullscreenVideo`),
  `apps/client/ClientCutscene.*` (game.json `"intro"`, env `AIVERSE_INTRO` / `off`, Lua `game.playVideo`, event
  `video_ended`).
- Robustness found on the way: `ClipStatus::missed` (fps slots with no game frame; the Mac clip with 28 pictures in
  4.8 s was a throttled window, not drops); ClipCapture asks again when its read-back request was replaced; silence
  fills sound gaps over 0.5 s (browser before the first click, stalled device); the last picture lasts until stop;
  screenshot runs (`AIVERSE_SCREENSHOT`) keep no game.json replay (the platform's read-back slot); `vc.quality` was
  lost in V5a (fixed). Web: clips/replays download; the clip notice waits for an asynchronous encoder to close the file.
- Web demo: `demos/video-screen` (intro + 10 s replay), pinned in `site/manifest.json` `webDemos.video-screen`.
- Tests: `video_clip` (testReplay, testSlowGame, missed = 0 in testRecord), `video_player` (testFullscreen),
  `video_clip_ops.py` replay case, `video_demo_frames.py` intro check, `tests/video/web/encode_probe.sh` with
  `REEL_PROBE_FLAGS=-DREEL_PROBE_REPLAY=1`.

## Evidence (real runs)
`docs/evidence/reel-video-v5-merged-linux.json` (sha d0ac680a, main merged in): video_* CTest on Linux (Xvfb, Vulkan lavapipe), the web encode probe plain
and in replay mode in headless Chromium, guards. Manual runs:
- Live F5 under Xvfb: replay 3.04 s, 88 pictures, notice on screen (`docs/evidence/reel-video/replay-f5-*.png`).
- Intro: 4:3 letterbox at frame 60, Escape to the menu (`intro-skip.png`).
- Web demo in headless Chromium (SwiftShader, about 5-8 game frames a second): intro full screen, Space skips, video
  screens in the match; F5 downloaded a 10.76 s replay (H.264 WebCodecs 960x540, 61 pictures, PCM of the same length),
  F6 a 5.34 s clip (34 pictures, sound the same length) (`web-demo.png`).

## Not run
Mac, Android phone, Windows for V5 (replay, full-screen, the new VideoToolbox key-by-time property). AAC in a browser.

## Next
Device runs through the coordinator; then flip roadmap `lens/reel-clip-recording` and `render/reel-video-playback`
to done at 4.2.0.
