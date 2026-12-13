# Gaussian splat scenes — G3 handoff (splat draw)

Stage commit: `eaac1bec096f` on `claude/project-thread-gn64qd` (merged with main before landing).
Area doc: docs/splats.md ("Drawing (G3)"). Manifest: docs/features/gaussian-splat-scenes.json.

## What changed
- `engine/render/splat/GpuSplatProject.h`: gather kernel (rank -> projected record, draw order), same
  catalog row `render.splat_project`; bit-exact (permutation).
- `engine/render/splat/SplatProject.h`: `makeSplatViewParams` overload from bounds + header (no O(n) per frame).
- `engine/render/splat/SplatRender.h`: draw texture layout, `gatherSplatsCpu`, CPU reference rasterizer.
- `engine/render/splat/SplatRenderer.h`: `SplatRenderer` / `SplatDrawInstance`: upload, per-frame prepare
  (GPU path or CPU path), instanced draw (GLSL ES + MSL), premultiplied, depth test, no depth write.
- `engine/render/splat/SplatRenderer3D.h`: `splatDrawView`, `drawSplats` (Renderer3D drawCustom glue).
- Tests: `tests/render/splat_gpu_fixture.h` (gather parity, rendered pixels vs CPU rasterizer: GPU path,
  CPU path, depth plane), `tests/render/splat_scene_fixture.h` (Renderer3D LDR/HDR frame, unlit box in front).

## Evidence (real runs, Linux cloud, software GPUs)
- docs/evidence/gaussian-splat-scenes-g3-gpu-vulkan.{json,log.txt} (lavapipe): parity PASS, render PSNR 46.72 dB,
  max diff 11, Renderer3D LDR/HDR frame PASS.
- docs/evidence/gaussian-splat-scenes-g3-gpu-gles.{json,log.txt} (llvmpipe GLES 3.1): parity + render PASS.
- splat_import, splat_project PASS on the merged tree. Mutation: flipping the conic cross-term sign in the
  fragment shader drops PSNR to 25 dB and fails the test.
- Frames: docs/evidence/gaussian-splat-scenes-g3-gpu.png, -gpu-occluded.png, -scene-hdr.png.

## Not run
- splat_gpu_metal (MSL of projection, gather and draw never compiled), Renderer3D frame on Metal/GLES,
  real GPUs, Windows, Android, WebGL2 in a browser (CPU path exercised only via forceCpuPath).

## Next
- Ask the coordinator for a Mac run of splat_gpu_metal.
- G4: .aspl chunked format, culling twin (compaction + indirect draw instead of degenerate instances), LOD, streaming.
