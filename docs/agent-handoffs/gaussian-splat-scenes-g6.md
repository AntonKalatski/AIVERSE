# Gaussian splat scenes — G6 handoff (depth from alpha, proxy surface)

Stage commit: `d4accf86` on `claude/project-thread-gn64qd` (on top of G5 `f7edb6a6`, G4 `874aebc7`). Main is frozen
until the v4.1.0 tag: G4-G6 are NOT in main yet; land them with one squash after the freeze.
Area doc: docs/splats.md ("Depth from alpha and the proxy surface (G6)").

## What changed
- `SplatRenderer.h`: depth pipeline (same shaders, colour writes off, depth write on); `draw` runs it after the
  colour pass with `meta.z` = alpha cut (flat varying `v_cut` / Metal `cut`). `setDepthAlphaCut` (default 0.5).
- `SplatRender.h`: `splatAlphaDepthCpu` reference.
- `SplatProxy.h` (CPU reference, grid, heightAt, mesh) and `GpuSplatProxy.h` (twin, integer atomics, 3 SSBOs);
  catalog row `render.splat_proxy` (Tolerance, baked data).
- MCP `splat_proxy` (OBJ output) in `apps/editor/core/SplatOps.cpp`; skill and docs updated.
- Tests: fixture `ProbeQuad` + depth-from-alpha case and `runProxy` (32k scan, 200k random) in
  `tests/render/splat_gpu_fixture.h`; `splat_scene` proxy closed form; `splat_ops` proxy OBJ.

## Evidence (Linux cloud, software GPUs)
- docs/evidence/gaussian-splat-scenes-g6-vulkan.* / -gles.*: depth from alpha 47.90 dB vs CPU reference, cut off ->
  probe covers all 153 600 px; proxy parity: 0 count / 0 top differences on both clouds; all G2-G4 cases still pass.
- Mutations: ignoring the cut in the fragment shader -> 18.64 dB, FAIL; wrong rotation row in the proxy kernel ->
  464 cells off by up to 44 mm, FAIL.
- docs/evidence/gaussian-splat-scenes-g6-scene.*, -ops.* (demo proxy at 0.25 m: 32x32, 842 cells, top 3.357 m,
  5 110 triangles).
- AiverseGame demo frame after G6 is pixel-identical to the G5 frame (no pass after the scan in that scene).
- check_twin_catalog OK (179), layers OK; gcc/clang -Wall -Wextra -Wpedantic -Werror -DNDEBUG clean for the
  fixture TU and SplatOps.cpp.

## Part 2: light probe from a scan (commit `bdb349ba`)
- `SplatLight.h` (lanes, finish, irradiance; L1 SH in the `bake::LightProbeGrid` layout) and `GpuSplatLight.h`
  (catalog `render.splat_light`, Tolerance); MCP `splat_light`.
- Evidence docs/evidence/gaussian-splat-scenes-g6b-{vulkan,gles,scene,ops}.*: CPU and GPU coefficients identical at
  three points on both drivers; closed form: one splat (a = w/4, b = w/2), closed grey shell gives pi g in every
  direction; demo point above the moss gets green-dominant light, more from below. Mutation (wrong direction
  component in the kernel) -> error 0.999, FAIL.

## Not run
- Metal, Windows, Android, web.

## Next
- G6 tail: shadows of meshes on the scan (sample the sun shadow map in the splat fragment shader); feed the
  probe into the renderer's ambient for models inside a scan; load the proxy as a collision model / nav input.
- G7: glTF KHR_gaussian_splatting, crop / cleanup / align, capture guide. G4 leftovers: compaction, streaming.
