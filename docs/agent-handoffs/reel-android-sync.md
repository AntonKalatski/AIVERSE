# REEL · Android clip sync · 2026-12-16

Resumed claude/project-thread-y73jso after merging main into
87509f6e9a9c28a70283d95cf17423f46475100e. The result matched main 7801d63e4e.
The synthetic platform case from tests/video/video_clip_test.cpp ran on
physical ARM64 Android API 35. MediaCodec returned 60 H.264 frames and AAC
at 48 kHz. Minimum PSNR 34.0 dB. Flash at 1.000 s, click at 1.043 s,
outside the 10 ms limit. Independent FFmpeg decode found the first loud
sample at frame 50048 on both channels. The encoder c2.android.aac.encoder
reported no encoder-delay key. Built-in replays passed in both threading modes.

Plan for reel-clip-recording and reel-video-playback in 5.0. Preserve any
reported delay and account for the identified encoder when absent. Check
the MP4 audio edit and the PCM passed to the mixer. Keep Windows outstanding.

## Device and mixer checks

Plan 186d22af6152d30d490db182b8fccb0db7e2da6a. Tested implementation
af4af64fa8493016bcdbf0ea48a6362ca0e3e3ef on the merged 7801d63e4e code.
engine/video/android/VideoEncoderAndroid.cpp reads encoder-delay or uses
the measured fallback only for c2.android.aac.encoder. API 28 functions
are dynamically resolved. engine/video/VideoPlayer.cpp applies audio
edits to the PCM delivered to the game voice. The first corrected MP4 had
a synchronized click but the rolling replay lost its first click.
engine/video/ClipRecorder.cpp now keeps AAC pre-roll and uses an exact
edit for a replay cut instead of rounding to the nearest packet.

Tests in tests/video/video_clip_test.cpp and tests/video/video_player_test.cpp.
See docs/evidence/reel-android-sync.json and its paired log. The Android
standalone probe ran the platform and replay cases on a physical ARM64
API 35 phone from an API 26 NDK build. The 60-picture synthetic H.264
clip with stereo 48 kHz AAC had 34.0 dB minimum PSNR and flash, click
and mixer transient at 1.000 s. FFmpeg decoded both channels at frame
48000. The replay retained all three pulses at 0, 1 and 2 s. The Mac
targets reused unchanged Mac quick libraries and recompiled all modified
Mac objects. Both complete test binaries passed, with 34.2 dB minimum
PSNR and the mixer click at 1.000 s. Layer, numeric and twin checks passed.
No camera or microphone used. No evidence yet for other Android codecs,
Windows Media Foundation or interactive phone playback. Next verify those
platforms before closing the 5.0 roadmap items. The Mac integration gate
must include this implementation before it enters main.

## Device verification follow-up

Synced main at 726af54fc21e05459532d9407fb713147a0b5258 on the same REEL branch.
The ordinary clip test permits built-in codecs on machines without a native
encoder. Add an explicit mode requiring H.264 and AAC for clip and replay,
exercise success and fallback, and check Windows x64 Media Foundation linkage.
Keep native Windows playback unverified until the test runs on Windows.

## Strict platform checks cb682bece8efe007c27d30c08642478a6a9f18a2

tests/video/video_clip_test.cpp and docs/video.md add --require-mp4.
The standard portable test still passes with a built-in encoder. The
strict test rejects that fallback and inspects actual tracks and samples
of both the clip and its rolling replay. docs/evidence/reel-strict-mp4.json
records the three macOS runs, Windows linkage and the site check.

The Mac test translation unit was compiled against the integration build's
libraries with the same REEL sources. The negative control links a built-in
only VideoCodec.cpp ahead of the archive. Native VideoToolbox/AudioToolbox
passed 60 pictures, mixer click 1.000 s and 74 replay pictures with first
flash and click at 0.000 s. The control passed normally and failed in strict
mode as intended. No camera, microphone or personal media used.

MinGW x64 GCC 16.2 compiled and linked the seven common video sources
and both Windows codec files with -Wall -Wextra -Werror, MFPlat and ole32.
Next run the strict test on Windows with Media Foundation enabled and
repeat it on the target Android devices. No Windows execution claimed.

## Game-clock capture on Metal

Main 87dc304cd1 merged at 2ae2b5689bcf9ad1ff3fe6f5adf41bc844322900.
The standalone game client on the combined tree 64d0e210cf returned 29
or 30 of 45 requested frames at 30 Hz. No encoder drops. A pending
readback can last three game frames. The original CTest expects 44 or 45.
Keep ordinary real-time capture asynchronous. Verify the existing
clip_record and replay operations with early and late drawable acquisition.
Use only demos/video-screen in temporary projects.

## Metal frame delivery

Implementation 8886780e172c74e1a47b83eb4a0ee8bbae13180b updates
engine/gfx/metal/GfxMetal.mm, tests/video/video_clip_ops.py,
docs/runtime-flags.md and docs/video.md. The explicit game-time clip
mode keeps Metal drawables readable. Only a submitted offline readback
can hold the next step while the completion handler copies pixels.
The ordinary asynchronous recording path and UI readability flag remain
independent. No idle barrier or change to the frame-count tolerance.

Integration 49e4aae99855468d0b3333d9a198ebd88c0af481 built the real
client, MCP and clip test. With AIVERSE_METAL_LATE_DRAWABLE=0 and =1,
video_clip_ops passed on demos/video-screen. Each 480x270 recording had
45 H.264 frames at 30 Hz over 1.5 s, zero dropped and zero missed.
Each replay had 31 pictures covering 1.033 s. The strict MP4 test also
passed with 60 pictures, mixer click at 1.000 s, and 74 replay pictures
with the first flash and click at 0.000 s. See the integration record
docs/evidence/combined-5-reel-clock.json. Real-time device recording
and timeout injection were not repeated. Next verify the combined
Mac client and the other Apple target in CI.

## Mac arm64 · 2026-12-16 · claude/project-thread-gn64qd

Merged a01f03307bb0c900f84689b2308d3fd4b1685d5d into this branch in
cdfd6566fc869497228a8d98d3eb214e8f304034. The only conflict was the
generated docs/devlog/live/site.json. Regenerated the feed. Preserved
the REEL timing changes in engine/video, engine/gfx/metal/GfxMetal.mm,
tests/video, docs/runtime-flags.md and docs/video.md. No CI changes.

Rebuilt VideoPlayer.cpp, ClipRecorder.cpp and the three tests under
tests/video with clang++ -arch arm64 -std=c++20 -DNDEBUG
-DAIVERSE_VIDEO_APPLE=1 -O0 -g0. Linked against compatible cached
Release libraries. See docs/evidence/reel-5-native-arm.json and log.
video_core_test and video_player_test passed. video_clip_test --require-mp4
passed with H.264 and AAC, 60 pictures, 34.2 dB minimum, flash and click
at 1.000 s, including the mixer. 74-picture replay started with both at
0.000 s. No physical input devices. Next run the actual Metal client,
both drawable paths and demos/video-screen with an offline audio mix.
Full Mac suite, Windows and device acceptance NOT RUN.

## Metal client repeat · 2026-12-16

Tested checkout 1f4bde756bf59edc60760beb82f9040b529a620f after the
arm64 handoff. docs/evidence/reel-5-metal-demo.json and its companion log
record the commands. Verified identical REEL, Metal, demo and playback
test inputs against 49e4aae998 before using the combined cached Mac
client and MCP, read-only. This is a repeat on that client, not a new
client build of the whole branch. No source, API, save or timing changes.

tests/video/video_clip_ops.py with AIVERSE_METAL_LATE_DRAWABLE=0 and 1
passed. ffprobe reported 45 H.264 pictures and 73 AAC packets in both
1.5 s clips. Each replay had 31 pictures covering 1.033 s.
tests/video/video_demo_frames.py --gfx metal ran from an isolated
copy. Luma changes 24.5 and 37.3 in the two screen interiors between
frames 150 and 330. Offline mix RMS 484. Letterbox 0.0, intro picture
85.5, menu top 31.0 after playback. Inspected the three frames in
docs/evidence/reel-5-metal-demo-{f150,f330,intro60}.png and verified
lossless PPM round trips with ffmpeg and cmp. docs/features/reel-video.json
retains separate platform scope. Windows Media Foundation, physical
devices, realtime recording, full Mac and CI NOT RUN. No camera or
microphone calls. Next run the same client checks on Windows and the
final merged Mac tree. No publication.

## Post-SIMD and site repeat

Site 844f5ed377e5f1cd2fa5989be361c3d19be4ed81 includes the three
Metal frames in docs/devlog/entries/2026-12-16-reel-metal-recording.json.
Tested a8d92a095249437038458a06e185a3842ae5c446, see
docs/evidence/reel-5-interop.{json,log.txt}. Mac arm64 video_core,
video_player (including persistence, map data, mixer stalls) and
video_clip --require-mp4 passed with the same 60 pictures, 34.2 dB
minimum, 1.000 s flash and mixer click, and 74-picture replay starting
on the flash and click. Built video_codec_config_test and ran both
FFmpeg checks in tests/video. All 275 frames from eight H.264 and
three HEVC clips decoded identically from the exported Annex B and
the input MP4. MOV and MP4 interoperability passed as well.

MinGW-w64 GCC 16.2.0 compiled both Windows backends. A first link
without VideoCodec.cpp missed VideoFrame::makeRgba. Including the
common codec and MP4 units resolved the missing symbol. Next record
the Windows link and imports and rerun the cached Metal client.
No Windows execution, capture devices or CI.

## Windows link and rejected shared cache

Interop evidence commit 8e456d69a742a6ea33c8ca394681f842565e9e73.
The next run on that SHA (docs/evidence/reel-5-verified.json and log)
linked a Windows x64 probe with MFPlat, mfuuid and ole32, and found
MFStartup, MFTEnumEx and MFCreateMediaType in its import table. The
subsequent Mac preflight stopped before launching the shared client.
Its Metal, ClipRecorder and VideoPlayer objects had been rebuilt after
the executable during another build. Exit 1 is retained as a failed
attempt outside test_reports. Next link a private arm64 client from
current Metal, ClipRecorder and VideoPlayer plus matching Release
objects. Repeat both drawable paths and the two-screen demo there.

## Private arm64 client

Rejection recorded at af972ac28245031c4a5c41b405bf8db86ed65342.
On that checkout compiled engine/gfx/metal/GfxMetal.mm with the Release
OBJCXX flags, -O1 -g0 -fobjc-arc. Linked a private AiverseGame from the
Release aiverse_client link command with that object and the current
VideoPlayer and ClipRecorder objects before libraries. Reused the Mac
arm64 Release MCP, client objects and resources. Checked ClientVideo,
VideoOps, demo and relevant headers against 7801d63e4e. No write to
the shared build. No new hot loops or changes to CPU/GPU algorithms.

See docs/evidence/reel-5-arm-metal.{json,log.txt}. Both Metal drawable
paths recorded 45 pictures with zero drops or missing game frames and
73 AAC packets. Each replay held 31 pictures and covered 1.033 s. In
demos/video-screen the two screen changes were 28.0 and 36.1. Mix RMS
484. Intro, letterbox and menu transition passed. Inspected both new
frames (-f150.png, -f330.png) and the intro, checked lossless conversion
by ffmpeg and cmp. The intro matched reel-5-metal-demo-intro60.png.
The site retains its previously verified frames from the combined client.

The same report checks Windows x64 link and imports. Compiled
engine/video/{windows/VideoCodecWindows,windows/VideoEncoderWindows,
CodecConfig,VideoCodec,Mp4}.cpp with x86_64-w64-mingw32-g++
-std=c++20 -DAIVERSE_VIDEO_WINDOWS=1 -O0 -g0 -I. and linked against
mfplat, mfuuid and ole32. No Windows host here. Next on Windows enable
AIVERSE_VIDEO_MEDIA_FOUNDATION and run video_clip_test --require-mp4
with platform codecs. Do not treat linking as runtime validation.
Camera, microphone, mobile hardware, full Mac and CI were not used.
Historical reports remain in checks.tests.evidence with their tested
revisions. The two current reports cover interop and Metal playback.
