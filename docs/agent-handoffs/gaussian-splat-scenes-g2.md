# gaussian-splat-scenes — stage G2 handoff (projection + sort)

Branch: `claude/project-thread-gn64qd`. Stage commit: `30fa4317c264862eb3355f34fe148c0aa7e08222`.

## What changed
- `engine/render/splat/SplatProject.h`: CPU reference. `SplatGpuRecord` (64 B), `SplatViewParams` (128 B
  uniform), `SplatProjected` (32 B), `SplatSortKey`; `packSplatRecords`, `packSplatSh`, `makeSplatViewParams`
  (key depth range from the cloud bounds), `projectSplatCpu`, `projectAndSortSplatsCpu` (stable sort).
- `engine/render/splat/GpuSplatProject.h`: GPU twin, one shader body (Metal + portable GLSL for Vulkan/GLES),
  `GpuSplatProject::projectAndSort` = projection kernel + `spatial::GpuRadixSort` on 16 key bits.
- `engine/compute/ComputeTwinCatalog.h`: row `render.splat_project` (Tolerance).
- Tests: `splat_project` (CPU closed-form), `splat_gpu_vulkan`, `splat_gpu_gles`, `splat_gpu_metal` (fixture
  `tests/render/splat_gpu_fixture.h`). CMake targets next to the SPATIUM GPU runners.

## Tests (real, Linux x86-64 cloud, Release)
- `splat_import` PASS, `splat_project` PASS.
- `splat_gpu_vulkan` on lavapipe (Mesa llvmpipe Vulkan) PASS; `splat_gpu_gles` on llvmpipe EGL surfaceless PASS.
  Both: 1 / 257 / 70 001 splats x 2 views, zero visibility/key/colour mismatches, max relative error 0.
- Mutation: changing the shader dilation 0.3 -> 0.31 on one axis fails the Vulkan parity test.
- `compute_profile` PASS (89 catalogued algorithms); `check_twin_catalog.py`: my rows OK (two pre-existing
  errors from main: engine/i18n/TextDirection.h, engine/ui/UiTextFit.cpp exempt markers without catalog rows).
- Evidence: docs/evidence/gaussian-splat-scenes-g2-{import,project,gpu-vulkan,gpu-gles}.json.
- NOT RUN: `splat_gpu_metal` (MSL path never compiled), real GPUs (only software rasterisers), Windows, Android.

## Notes
- GLSL ES reserves `packed`: do not use it as an identifier in shared bodies.
- Culled splats keep key 0xffff and radius 0, so the renderer draws all instances; no counters/atomics.

## Next (G3)
Render pass: instanced quads in `Renderer3D::drawCustom` reading `projected` through the sorted keys,
premultiplied back-to-front blending in scene-linear HDR before PRISMA, depth test against opaque geometry;
CPU-sort path for WebGL2; first frame capture in the cloud; ask the coordinator for a Mac run of
`splat_gpu_metal` together with the G3 render check.
