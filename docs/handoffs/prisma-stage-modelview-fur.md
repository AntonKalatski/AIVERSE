# Model viewer raster sampling · 2026-12-13

Implementation `634edba7b2411ce1120dffed2dc4385b19c34a9e`, branch `feature/aiv20261213_fur`.
Only the host in `apps/modelview/main.cpp` changes the rendering path. With
AIVERSE_MACRO_SSAA=2 or 4 the viewer requests High HDR, uses Prisma::renderSizeForOutput
and checks macroRasterSamplingActive before passing PRISMA to Renderer3D. It resolves
before drawing the native HUD. Without a request, on failed init or without an admitted
rate the viewer keeps native rendering. No changes to shaders, settings schema, input,
Studio or game defaults. See `docs/modeling.md` for a capture command and limits.

On Metal at 1280×720 with the PC GLB, --lod-report returned 238030 main and shadow
triangles at all three settings. RASTER_REPORT confirmed rates 2 and 4 with resolved=1.
See bear-native.png and bear-metal.png in `docs/devlog/media/2026-12-13-studio-fur/`.
The HDR path changes light response. Up to 16 raster sites per output pixel apply to
the entire 3D view. No frame-time guarantee. The macro_screen test and Metal compositor
fixture with AIVERSE_MACRO_SSAA_GPU=1 cover planning, native, 2×2, 4×4 and reduced
budget cases with maximum measured error one byte. Commands and results in
`docs/evidence/modeling-fur-soft-mac.json` and its log. Other backends and moving
camera aliasing need testing before wider use. No merged-tree or release gate.
