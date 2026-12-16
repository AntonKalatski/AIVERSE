# Video mocap · file ranges and pause alignment

2026-12-16 · implementation c0c8e7de711f2b9a64cb4b6989e0f284e9edb73e on claude/project-thread-3361bp.
See docs/agent-handoffs/video-mocap-c12-file.md and docs/evidence/video-mocap-c12-file-mac.json.

VideoMocapPanel uses StudioInput for start, inclusive end, frame step and
limit. videoMocapModel finds the latest sampled pose at the playhead with
a binary search and anchors lanes to actual timestamps. A paused overlay
requests the exact source time. Changing the source or resuming playback
invalidates a pending still. No input bindings, new bridge or camera changes.

Nine model tests, TypeScript and Vite passed. The CLI verified paused-frame
selection against rotated MOV pictures. Native WebView visual acceptance,
undo and actual device capture remain unverified. Next inspect a trimmed
variable-rate test movie and confirm overlays align after reopening.

| Subsystem | Status | Remaining work |
|---|---|---|
| File estimate and persistence | implemented in source | Test a variable-rate handset fixture with production weights. |
| Studio and Inspector | partial | Inspect a real native window, scrub, switch sources and verify alignment visually. |
| Metal | implemented in source | Benchmark real pose weights on a host GPU session. |
| Device capture | not tested | Outside this file-only stage. |
| Release | partial | Full Mac gate, CI, web demo and site publication by the integrator. |

Studio paths
- apps/studio-web/src/panels/VideoMocapPanel.tsx
- apps/studio-web/src/panels/videoMocapModel.ts
- apps/studio-web/tests/videoMocap.test.mjs
