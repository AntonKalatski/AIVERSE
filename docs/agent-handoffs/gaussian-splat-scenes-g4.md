# Gaussian splat scenes — G4 handoff (chunks, culling, LOD, .aspl)

Stage commit: `874aebc7` on `claude/project-thread-gn64qd` (branch merged with main 0b01ff9f before the
stage). Main is frozen until the v4.1.0 tag: this stage is NOT in main yet; land it with a squash after the freeze.
Area doc: docs/splats.md ("Chunks, culling and LOD (G4)", "`.aspl` format and `splatconv` (G4)").

## What changed
- `engine/render/splat/SplatChunks.h`: chunk draw order (256 splats, Morton, importance inside), bounding
  spheres; catalog row `render.splat_chunk_order` (Exempt: load-time code).
- `SplatProject.h` / `GpuSplatProject.h`: chunked record layout (chunk records after the splats), chunk
  frustum test + importance-prefix LOD in the projection (flag bit 1, `depth.w` = LOD bias), same steps on
  CPU and GPU. `packSplatRecordsChunked`, `packSplatShChunked`, `setSplatChunked`.
- `SplatRenderer.h`: upload builds the chunk order (or takes the .aspl table), `setLodBias` (default 1).
- `SplatAspl.h/.cpp`: .aspl writer/reader (quantised streams, zstd in host builds), `SplatFormat::Aspl`,
  `SplatImportResult::chunks`. `tools/splat/splatconv.cpp` CLI (target `splatconv`, tools builds).
- CMake: SplatAspl.cpp in aiverse_splat, `AIVERSE_SPLAT_ZSTD_WRITE` when full zstd exists, GPU runners link aiverse_splat.

## Evidence (Linux cloud, software GPUs)
- docs/evidence/gaussian-splat-scenes-g4-import.*: .aspl round trip (zstd 27 860 B vs PLY 237 512 B for 1000
  splats at SH 3), quantisation bounds, refusal of truncated/foreign files. Mutation (rotation bit order) fails.
- docs/evidence/gaussian-splat-scenes-g4-project.*: chunk invariants, conservative culling (visible set equal).
- docs/evidence/gaussian-splat-scenes-g4-gpu-vulkan.* / -gpu-gles.*: parity identical in 4 views x plain /
  chunked / LOD 0.25 layouts; LOD bias 1 far view draws 11 781 of 32 000 splats at 37.99 dB vs all; scan from
  .aspl renders at 46.65 dB vs original; Vulkan Renderer3D frame PASS.
- splatconv run by hand on a 5000-splat PLY: 280 360 -> 81 248 bytes; .aspl -> .aspl is byte-stable.
- compute_profile, compute_policy, compute_twin_catalog PASS; gcc/clang -Werror syntax clean; layers OK.

## Not run
- Metal (splat_gpu_metal never run), real GPUs, Windows, Android, WebGL2 in a browser.

## Next
- G4 leftover: compaction of culled splats before the sort, chunk streaming from .aspl.
- G5: SplatScene ECS component, persistence, Studio placement/inspector, MCP ops, skill.
