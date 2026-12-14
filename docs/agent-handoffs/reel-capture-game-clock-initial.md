# REEL: video pictures follow game time in capture runs

Base: main at f9c6428886. Branch `fix/video-demo-frames-deterministic`, code commit 281f75b6f3.

## Problem

`video_demo_frames` (`tests/video/video_demo_frames.py`) flakes on Linux CI (x64 clang, earlier arm64):

```
left screen mean 110.2 -> 110.8
right screen mean 111.3 -> 92.4
FAIL left screen did not change between frame 150 and 330
```

The right screen gives the same means on every run; the left screen differs from run to run.

The demo (`demos/video-screen/maps/screens.json`) plays one 4 s looping clip on two screens. The left one has sound; the right one is `muted` at `rate` 0.5.

- `engine/video/VideoSystem.cpp:65`: only an unmuted clip at rate 1.0 has `soundOn`, so only the left screen plays a voice.
- `engine/video/VideoSystem.cpp:113-130`: while the voice plays, its time (`voiceState().time`) is the clock: `heard` goes to `VideoPlayer::update`, which calls `MediaClock::syncToAudio` (`engine/video/VideoPlayer.cpp:127`). Without a voice, game time drives the clock (`advance(dtUs)`).
- `engine/platform/linux/PlatformLinux.cpp:221` and `engine/platform/PlatformCommon.h:81-95`: in capture runs (`AIVERSE_EXIT_AFTER_FRAMES`) every frame advances by exactly 1/60 s, whatever the machine speed.
- `engine/audio/AudioEngine.cpp:176-181` and `:198`: the voice time advances in the device callback. The test uses `AIVERSE_AUDIO=null`, which is miniaudio's null device; it calls back in real time on its own thread.

So the right screen's picture at frame N depends only on N, but the left screen's picture depends on how much wall-clock time the run took to reach frame N (load, software GPU, runner load). The two capture runs land on random points of the 4 s loop, and sometimes on a similar picture: then the test fails. The failing runs are just those where the two random points look alike.

A second, smaller race: in capture runs the picture was still decoded on a worker thread, so a slow decoder could leave an older picture on screen.

## Change

- `VideoSystem::Host::audioClock` (default true). When false, the sound still plays as a voice but the picture follows game time (`engine/video/VideoSystem.h`, `engine/video/VideoSystem.cpp`).
- `apps/client/ClientVideo.cpp`: in capture runs (`AIVERSE_EXIT_AFTER_FRAMES`) the client sets `audioClock = false` and `threaded = false` (the existing in-frame decode). Frame N then picks the same picture on every machine. Picture and sound are not in sync in such runs; the captured sound is unchanged.
- `docs/video.md`: the flag and the capture-run exception.
- `tests/video/video_player_test.cpp`: `testCaptureGameClock` runs the system with `audioClock = false` three times, with the mixer rendering 0, 800 or 3000 frames per step. The position must equal the summed game time and the shown pictures must be the same in all three runs; the voice must still play.

Normal play (no `AIVERSE_EXIT_AFTER_FRAMES`) is unchanged.

## Verification

- Windows MSVC Debug, target `aiverse_video_player_test`: `ctest -R ^video_player$` passes. With the `VideoSystem.cpp` change reverted, `testCaptureGameClock` fails (`positionUs == gameUs`), so the check covers the fix.
- Probe (fix plus a forced failure so CI prints the means), Linux x64 clang and arm64 gcc. Right screen 111.3 -> 92.4 in every job. Left screen 100.2 -> 111.8 in three jobs and 99.9 -> 111.4 in one. Before the fix the left screen changed from run to run (upstream CI: 110.2 -> 110.8, 92.3 -> 91.7). Runs: https://github.com/VirtualMaestro/AIVERSE/actions/runs/49170572064, https://github.com/VirtualMaestro/AIVERSE/actions/runs/49170773557
- Second probe: it also prints each video's clock position at the last frame. In all 4 jobs the positions are the same: at frame 150 left 1866704 us and right 933296 us; at frame 330 left 866764 us and right 2433236 us. Each capture has 112 played frames and 292 played frames. One job again shows left 99.9 -> 111.4, the others 100.2 -> 111.8. The video pick is therefore deterministic. The 0.3 left offset comes later, in rendering or capture, and was not investigated further. Both left captures land one frame after a picture change (20 fps pictures, 3 frames each); the right ones land two frames after. That fits a picture that is sometimes one frame late on screen. The left change stays about 11.5 against the limit of 2. Runs: https://github.com/VirtualMaestro/AIVERSE/actions/runs/49175448095, https://github.com/VirtualMaestro/AIVERSE/actions/runs/49175451887
- Fix branch, Linux x64 clang and arm64 gcc, `ctest -R "^(video_demo_frames|video_player)$"`: both tests pass on both platforms in two runs. https://github.com/VirtualMaestro/AIVERSE/actions/runs/49174805403, https://github.com/VirtualMaestro/AIVERSE/actions/runs/49174809494

## Not run

- macOS and the Mac quick gate.
- Windows `video_demo_frames` (the test is registered on Linux only).
- The cause of the 0.3 left-screen offset in some captures (see above): a picture up to one frame late in rendering or capture, not the video clock.
- Android: capture runs there keep a real-time frame clock, so the change only moves the picture clock from the voice to that clock.

## Next step

Review and squash into main.
