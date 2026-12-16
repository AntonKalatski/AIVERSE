# MIMIC C12 · trimmed file estimates and synchronized overlays

2026-12-16 · claude/project-thread-3361bp. Implementation c0c8e7de711f2b9a64cb4b6989e0f284e9edb73e.
The branch was synchronized with main 5e16bb0805 in 18417a2e03 before edits.
Command, SHA and log digest in docs/evidence/video-mocap-c12-file-mac.json. See docs/evidence/video-mocap-c12-file-mac.log.txt for the output.

VideoCaptureResult keeps each estimated picture's presentation timestamp in
videoPtsUs. The track still uses seconds relative to the requested start.
mocap_get returns videoTime for individual samples and keeps the timestamp
array out of paged summaries. The file format is additive. Older takes without
timestamps fall back to t and cannot recover a lost trim offset automatically.
Argument checks and serialization are I/O and control. No algorithm, numeric
tolerance, project dependency or authoritative ECS data changed.

Mac debug x86_64. Recompiled MocapOps, the estimator and Metal tests using
matching CMake flags and linked against compatible local Mac objects. The
focused executables were named modeling, estimate, aiversemcp and metal in
$BUILD_ROOT. MIMIC_TEST_BIN supplied the unchanged REEL test writer and six
unchanged test executables. Use the standard CMake names in docs/video-mocap.md.
The native and Python runners used --files-only. Neither camera devices nor
file-camera emulation, microphones, personal recordings or phones were used.

The native MJPEG test measured 1.23 px worst error and kept four samples from
81–300 ms at stride 2. CLI reopened three samples of a rotated MOV with a
three-frame limit. Their PNGs matched references byte for byte. The shipped
procedural REEL demo returned 0.10, 0.25, 0.40, 0.55 and 0.70 s. These use a
synthetic SimCC graph and establish no detection accuracy on humans. The
separate synthetic 90-frame walker test covered lifting, cleanup, contacts,
solve and model persistence. Core, feet, solve, lift, fingers, face and Metal
passed. Registry audit covered declared tools. No C12 real-weight, device or
full game benchmark. Earlier reports remain historical in checks.tests.evidence.

Studio model tests passed 9/9. An initial isolated build omitted the shared
type schema and branding asset. Repeating with the complete repository
layout passed TypeScript and Vite with a large-chunk warning. Layers, skills,
compute catalog and site validation passed. Next check a variable-rate test
movie in the native window and profile an existing GPU session.

| Subsystem | Status | Remaining work |
|---|---|---|
| File estimate and persistence | implemented in source | Test a variable-rate handset fixture with production weights. |
| Studio and Inspector | partial | Inspect a real native window, scrub, switch sources and verify alignment visually. |
| Metal | implemented in source | Benchmark real pose weights on a host GPU session. |
| Device capture | not tested | Outside this file-only stage. |
| Release | partial | Full Mac gate, CI, web demo and site publication by the integrator. |

Changed implementation paths
- apps/editor/core/MocapOps.cpp
- apps/studio-web/src/panels/VideoMocapPanel.tsx
- apps/studio-web/src/panels/videoMocapModel.ts
- apps/studio-web/tests/videoMocap.test.mjs
- docs/devlog/live/site.json
- docs/devlog/systems.json
- docs/features/video-mocap.json
- docs/video-mocap.md
- engine/animation/capture/CaptureVideo.h
- skills/gameplay/aiverse-motionweave/SKILL.md
- tests/animation/video_mocap_estimate.cpp
- tests/animation/video_mocap_ops.py
