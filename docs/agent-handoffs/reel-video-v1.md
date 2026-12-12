# reel-video — stage V1 handoff (core)

Owner: render. Branch: claude/project-thread-y73jso. Tested SHA: 74c6069b38e5ffc9c72f8ad0c54463cc4fd80863.

## What landed

- Plan: docs/video.md (codecs platform-first, architecture, twins, stages V0-V5). Roadmap items with target 4.2.0:
  render/reel-video-playback (in-progress), lens/reel-clip-recording (planned); releases.json 4.2.0 summary.
- engine/video (library aiverse_video, no engine dependencies):
  - Mp4.h/.cpp: ISO BMFF demuxer (moov only in memory, bounded reads, avcC/hvcC/esds/pcmC, ctts v0/v1, stss,
    stco/co64, edit list offset, tkhd rotation, PCM chunks collapsed) and muxer (ftyp + 64-bit mdat + moov at end;
    H.264/HEVC/Motion-JPEG video, AAC/PCM audio, rotation, run-length tables, co64 when needed).
    Fragmented MP4 (moof) is rejected with an explicit error.
  - VideoCodec.h/.cpp: decoder/encoder interfaces, constant backend list (no static-init registration), built-in
    Motion-JPEG (private static stb_image JPEG / stb_image_write) and PCM s16 backend.
  - VideoColor.h + GpuVideoColor.h: integer YUV<->RGB (BT.601/709, limited/full, NV12/I420), GPU twin BitExact,
    catalog ids video.yuv_to_rgb, video.rgb_to_nv12; exempt rows video.container, video.builtin_codec, video.media_clock.
  - VideoClock.h: MediaClock (game-time or audio master, rate, loop) and pickFrame (late-frame drop).
  - VideoFrameReader.h/.cpp: CPU frames in presentation order, seek to sync sample, PCM audio blocks.

## Tests (real, Linux x86-64, lavapipe Vulkan)

Evidence: docs/evidence/reel-video-v1-linux.json (+ .log.txt), command in the report.
- video_core: color reference values and round trips, MOV/MP4/co64 round trips with Motion-JPEG + PCM (PSNR > 30 dB,
  PCM within 1/16384), H.264 tables (ctts, stss, rotation, avcC, AAC esds), muxer errors, truncation and 400 random
  corruptions (also built with ASan/UBSan locally: clean), clock and frame pick.
- video_ffmpeg_interop: ffprobe/ffmpeg read REEL .mov and .mp4 (streams, packet count, duration, rotation, pictures
  > 30 dB, PCM length); REEL demuxes ffmpeg's H.264+AAC (B-frames) and Motion-JPEG+PCM with the same sample counts,
  sync samples and pts as ffprobe; REEL decodes ffmpeg Motion-JPEG at ~47 dB vs ffmpeg.
- compute_gpu_vulkan: video color twins bit-identical (4 color spaces x 5 sizes, sliced 2688x1600).
- compute_twin_catalog, genre_free_engine, numeric_mode_debt: pass.
NOT RUN: Metal and GLES twin (no Mac/EGL here), Windows/MSVC build of Mp4.cpp (uses _fseeki64 path), Mac quick gate.

## Next

V2: ECS components VideoSource/VideoPlayback/VideoScreen + system, texture upload through GpuVideoColor, sound of a
video into AudioMixer (audio-master clock), in-world screens; MCP video_* ops, Studio panel "video", skill aiverse-video.
Consumer: the "motion capture from video" thread wants VideoFrameReader (done) and CameraCapture (V3).
