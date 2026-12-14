# REEL V4b handoff: platform H.264/AAC encoders for clips (4.2.0)

Branch `claude/project-thread-y73jso`. Stage commits 397001fc (WebCodecs encoder, avcC builder, PCM fallback) and
d84df851 (VideoToolbox, MediaCodec, Media Foundation encoders, platform check in `video_clip`); this handoff, the
manifest, the devlog update and the evidence follow in the next commit. Lands in main as one squash.

## What landed
- `engine/video/web/VideoEncoderWeb.cpp`: WebCodecs `VideoEncoder` (H.264 High, level from the macroblock rate,
  BT.709 limited, real time, avcC from `decoderConfig.description`) and `AudioEncoder` (AAC-LC, f32). Asynchronous
  (`inFlight` / `collect`). `isConfigSupported` is asked once at load; an encoder the browser says no to is skipped.
- `engine/video/apple/VideoEncoderApple.cpp`: VTCompressionSession H.264 High (real time, no reordering, NV12 pool
  buffers, BT.709 tags; samples from the output callback through `collect`, avcC from the format description's
  SPS/PPS) and AudioConverter AAC-LC (1024-frame packets, silence-padded last packet).
- `engine/video/android/VideoEncoderAndroid.cpp`: AMediaCodec "video/avc" (NV12 = color format 21, stride and
  slice height from the input format on API 28+, CODEC_CONFIG -> avcC) and "audio/mp4a-latm" (16-bit PCM in).
- `engine/video/windows/VideoEncoderWindows.cpp`: Microsoft H.264 / AAC encoder MFTs (sync), behind
  `-DAIVERSE_VIDEO_MEDIA_FOUNDATION=ON` with the decoder.
- `CodecConfig`: `makeAvcC` (x264's avcC byte for byte, High-profile tail) and `lengthPrefixedFromAnnexB` (drops AUD,
  moves in-band SPS/PPS out).
- `ClipRecorder`: AAC access units always 1024 frames; tracks wait for the AAC config; video encoder refusing the
  size -> built-in Motion-JPEG (.mov, 1280x720); audio encoder refusing at start or failing before the tracks are
  written -> PCM with silence for the sound it already took (.mov).
- Tests: `tests/video/web/encode_probe.sh` (+ `.cpp`, `.cjs`, `encode_check.py`), `video_clip` pins the built-in
  codecs for byte-exact checks and adds `testPlatform` (skipped with only built-in codecs).

## Evidence (real runs)
`docs/evidence/reel-video-v4b-linux.json` (sha d84df851, exit 0):
- `video_clip`, `video_codec_config`, `video_core` pass (Linux: platform check skipped, built-in only).
- Headless Chromium: H.264 High 320x180, 60 pictures, 2.000 s, min PSNR 33.5 dB, flash and click at 1.000 s. That
  Chromium has no AAC encoder: sound falls back to PCM (.mov), also with the support answer withheld
  (`REEL_PROBE_SLOW_SUPPORT=1`: the AAC encoder fails at run time, fallback, same result).
- MinGW `-Werror` of the Media Foundation encoders, ClipRecorder and the test; also linked with mfplat/mfuuid/ole32.
- emcc `-Werror` of the WebCodecs encoder; twin catalog has no video/clip findings; numeric guard ok.
- Android encoder checked only for C++ syntax against stub NDK headers (no NDK in the container).
- Apple encoder NOT compiled here (no Apple SDK).

## Not run (needs devices, via the coordinator)
- Mac: build `aiverse_video_clip_test` and run it; expect "platform encoders: video videotoolbox/h264, audio
  audiotoolbox/aac, 60 pictures, .mp4" and the PSNR/sync line. Then a game clip with F6.
- Android phone: same test binary or a game clip with F6 (MediaCodec); check ffprobe of the clip.
- Windows with `-DAIVERSE_VIDEO_MEDIA_FOUNDATION=ON`: same test.
- A browser with an AAC encoder (Chrome stable, Safari): `encode_probe.sh` should give .mp4 with AAC.

## Next
V5: instant replay (ring of encoded samples), full-screen skippable clips, web demo.
