# Single-sample WebGL2 canvas on the web

Base: main at 7d8b7b3cdd. Branch `fix/web-webgl2-single-sample-backbuffer`, code commit
ab3678f9bfc60bd7fac5610c9de3276240955278.

## Problem

`createWebGLContext` (`engine/platform/web/PlatformWeb.cpp`) has asked for `antialias = EM_TRUE` since the initial
commit, so browsers gave the canvas a 4x MSAA backbuffer. `Renderer3D::render` draws the scene into PRISMA's own
single-sample target whenever post-processing is active (`mainPass = post_ ? post_->scenePass(...) : screenPass`),
so the multisampled canvas only received the final composite and the UI. It smoothed no 3D edge and still cost GPU
time (multisample storage and resolve every frame).

Native backbuffers are single-sample already: the Android EGL config has no `EGL_SAMPLES`, the D3D swapchain uses
`SampleDesc.Count = 1`, and the WebGPU canvas has no MSAA.

## Change

- `createWebGLContext`: `a.antialias = EM_FALSE`, with a comment that names the reason.
- Behaviour change: a project with no active post-processing now gets no MSAA on the web, the same as on native.

## Test

No automated test checks the canvas sample count.

Device measurements with builds of this commit: the CI web build of main + the ClientSplats `[[maybe_unused]]`
fix (before, MSAA 4x canvas) against the same plus this change (after, single-sample canvas; the probe reports
`samples` 4 vs 0). Skirmish `map=0&spectate`, ABBA x2, median fps.

| Device | Before (MSAA 4x) | After (no MSAA) | Change |
|---|---|---|---|
| iPhone 8 (Apple A11 GPU), Safari | 35.3 fps, 89% frames over 20 ms | 43.3 fps, 16% frames over 20 ms | +22.7% |
| iPad (Apple A16 GPU), Safari | 55.5 fps, 21.6% frames over 20 ms | 56.7 fps, 1.8% frames over 20 ms | +2.2%, long frames -92% |
| Lenovo Tab M10 (PowerVR GE8320), Chrome | 18.85 fps | 20.5 fps | +8.8%, every after run above every before run |
| Galaxy S7 (Mali-T880 MP12), Chrome | 17.65 fps | 17.65 fps | same (CPU-bound) |
| Galaxy J5 (Mali-T830 MP1), Chrome | 13.05 fps | 13.1 fps | same (CPU-bound) |

An earlier run with the attribute overridden at runtime on an older build agreed (Lenovo +7.5%, iPad long frames
20.6% -> 1.0%, S7 and J5 same). Screenshots with MSAA on and off on the Galaxy S7 and the Lenovo Tab M10 show the
same stair-stepped 3D edges.

CI, GitHub Actions on the fork: run 49392042770 (this branch alone) failed in the web build on main's
`apps/client/ClientSplats.h:67` unused private field (fixed separately); run 49395653009 (this branch with that fix
merged): web build and Chromium smoke passed.

## Not run

- macOS and iOS native (not affected: the change is in a web-only file); the Mac quick gate.

## Next step

Review; squash into main after the ClientSplats fix (main does not build for the web without it).
