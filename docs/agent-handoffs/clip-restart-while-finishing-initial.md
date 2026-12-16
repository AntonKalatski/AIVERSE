# A clip start while the previous web clip is still finishing no longer destroys it

Base: main at 5ac7b9c53b. Branch `fix/clip-restart-while-finishing`, code commit
166f9d89339178e964662077b9a2cc2dce67ed59.

## Problem

Unthreaded with an asynchronous encoder (the web build, WebCodecs), `ClipRecorder::stop()` returns before the file is
complete: the encoder flush is still pending. `ClipCapture::stop()` (`engine/video/ClipCapture.h`) therefore keeps
`recorder_` until `pumpFinish()`, called every frame, sees it finished. `ClipCapture::start()` called `stop()` and then
`recorder_ = std::make_shared<ClipRecorder>()`, which destroyed the still-finishing recorder: its `finishStep()` never
reached `writer.finish()`, the first file had no `moov` box (it does not play), and the client never announced it or
offered it for download, while the status read at stop already said ok. In the client this happens when the player stops
a clip and presses record again within a few frames (`ClientClip::toggle` -> `Impl::start` -> `capture.start`).

## Change

- `engine/video/ClipCapture.h`: after `stop()`, `start()` returns false with `"the previous clip is still finishing"`
  while `recorder_` is still set and writes a file (`status().path` not empty). An instant replay recorder keeps no file
  open (`saveReplay()` writes its files) and is replaced as before, so the client's replay memory does not turn itself
  off (`startReplay()` treats a start failure as permanent). Threaded and synchronous recorders are unchanged: their
  `stop()` completes the file and resets `recorder_`.
- `apps/client/ClientClip.cpp`: `Impl::start` first runs `pumpFinish()` when a clip is waiting to be announced, so a clip
  that completes there is still announced; a refused start shows the existing "failed" notice with the reason above.

## Test

`tests/video/web/encode_probe.cpp` gains `-DREEL_PROBE_RESTART=1` (`REEL_PROBE_FLAGS`): a picture-only clip through
`ClipCapture` (a stub device hands the probe pictures to `captureNextFrame`; no mixer), 60 pictures at 30 fps; in the frame
of `stop()` a second `start()` to another path. The probe requires that the first clip was still finishing after `stop()`
(so the case is not vacuous), that the second start is refused, that `pumpFinish()` then completes the first file with a
top-level `moov` box, and that a start after that succeeds. `encode_check.py` accepts `none` as the audio argument for a
picture-only clip; `encode_probe.sh` passes it in this mode.

Windows, emsdk em++ `-O1`, headless Chromium through Playwright:

```
REEL_PROBE_FLAGS=-DREEL_PROBE_RESTART=1 tests/video/web/encode_probe.sh "$OUT"
```

Before the fix (`engine/video/ClipCapture.h` from main, probe from this branch):

```
OPEN video=webcodecs audio= path=/clip.mp4
RESTART first finishing after stop=1, second start accepted
RESTART first file moov=0, start after finishing accepted
FAIL a start while the first clip was finishing replaced it (first file moov=0)
```

Exit 1.

After the fix:

```
OPEN video=webcodecs audio= path=/clip.mp4
RESTART first finishing after stop=1, second start refused: the previous clip is still finishing
RESTART first file moov=1, start after finishing accepted
DONE path=/clip.mp4 video=webcodecs/h264 frames=60 dropped=0 320x180 bytes=55999
  streams: video h264 High 320x180 60 frames, audio None None Hz xNone, length 2.000 s
  min PSNR 27.3 dB over 60 pictures; flash at 1.000 s, click at -1.000 s
FAIL PSNR 27.3 dB (30 dB floor)
```

The first file is complete and decodes to all 60 pictures with the flash at 1.000 s. `encode_check.py` fails only on its
PSNR floor. The probe's default mode (no flags: ClipRecorder with H.264 + AAC, a path this change does not touch)
gives the same result on the same machine, so this is the browser's encoder quality there, not this change:

```
DONE path=/clip.mp4 video=webcodecs/h264 audio=webcodecs/aac frames=60 dropped=0 320x180 bytes=97657
  streams: video h264 High 320x180 60 frames, audio aac 48000 Hz x2, length 2.005 s
  min PSNR 27.3 dB over 60 pictures; flash at 1.000 s, click at 1.000 s
FAIL PSNR 27.3 dB (30 dB floor)
```

Linux CI on the fork (with the open build fixes for main merged in): gcc builds `aiverse_client` and
`aiverse_video_clip_test`, ctest `video_clip` passes; the Emscripten build of the client passes the web smoke test in
Chromium.

## Not run

- Windows, macOS, iOS, Android builds; the Mac quick gate.
- A record press during finishing in the web game client itself (the probe drives `ClipCapture` directly).

## Next step

Review; squash into main.
