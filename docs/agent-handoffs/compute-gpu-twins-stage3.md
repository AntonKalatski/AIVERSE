# compute-gpu-twins — Stage 3 handoff (BC texture encoding)

Owner: ecs (render file touched: engine/render/TextureBcGpu.h). Branch `claude/project-thread-5ds60o`, stage commit ea51a94c577ba026f1e1c03d0bdab47fe946bcc9.

Audit correction: a Metal/Vulkan GPU BC encoder already existed (`gpuBcSource`, used by the texture graph GPU
owner, checked against the CPU by decoded error only). Not duplicated: its block functions became one string
`kGpuBcFunctions`, used unchanged by `gpuBcSource` and by the new `GpuBcEncoder`, which runs on Vulkan, GLES 3.1
and Metal through engine/spatial/GpuComputeKernel.h and supports any w x h up to 1024.

- `encode`: bit-identical to `encodeLevel` (71104 blocks, 9 sizes, BC1/BC3/BC4/BC5).
- `downsample`: `nextMip`; GPU-TWIN exempt (baked texture output, float pow), tolerance max 2 units and PSNR >= 50 dB;
  lavapipe and llvmpipe were exact.
- Area note added to docs/agents/render-resources.md; skill aiverse-texture-rhi; docs/compute-gpu.md.
- TextureGraphGpuOwner.h still compiles (syntax-only check); its pipeline is unchanged.

Tests (real, on the stage commit): docs/evidence/compute-gpu-twins-s3-vulkan.json, compute-gpu-twins-s3-gles.json PASS.
NOT RUN: Metal, Android, Mac quick gate.

Next: stage 4, map generation (engine/game/gen: GenNoise, corner heights, planet faces, BFS distance).
