# compute-gpu-twins — Stage 10 handoff (GPU cloth on Vulkan and GLES)

Release target 4.1.0 (user "Бери все" on the 4.1.0 list, item "Cloth GPU-твин на Vulkan/GLES"). Owner: cloth, plus one
GLES backend capability (render resources). Branch `claude/project-thread-5ds60o`, stage commit fa2c44f9d17cefd8345bc248ba7ae94457b3dffd.

- `engine/cloth/ClothComputeShaders.h`: one kernel body (`kClothComputeBody`) + Metal / GLSL preludes,
  `clothComputeSource(metal)`. Replaces the separate Metal and GLSL 4.30 kernels (the GLSL one never ran: Vulkan
  rejected `#version`, 12 buffers + RGBA32F image did not fit the Vulkan / GLES layouts). ABI: storage buffers 0..6
  (particles = positions|previous|velocities, edges, lambdas, jobs|sources, inputs|capsules, sleep states|moving
  flags, render positions), std140 uniforms at slot 8 (Vulkan StorageUniforms 9 slots, GLES portable mask 0x7f).
  Mode 3 sets the moving flag with read-then-or (no shared memory / simd_any).
- `engine/cloth/ClothGpu.cpp` / `ClothGpu.h`: packed buffers; render texture is an ordinary RGBA32F texture filled
  by `copyStorageBufferToTexture2D` after each compute step (Metal / Vulkan already had it).
- `engine/gfx/gl/GfxGL.cpp`: GLES `supportsStorageBufferTextureCopy` / `copyStorageBufferToTexture2D` (RGBA8 /
  RGBA16F / RGBA32F, level 0, `GL_PIXEL_UNPACK_BUFFER`, memory barrier first, unpack state restored).
- Tests: `tests/cloth/gpu_parity_fixture.h` (+ runners vulkan / gles / metal, engine/cloth/CMakeLists.txt): 4 scenes vs
  colour-ordered CPU solver, GPU sleep/wake, negative check; `tests/cloth/FakeDevice.h` gains the copy capability,
  `tests/cloth/gpu.cpp` checks the copy happens.
- Docs: docs/cloth.md (GPU section + "Сверка GPU с CPU"), docs/compute-gpu.md "Cloth", skill aiverse-cloth.

Tests (real, Linux x64; docs/evidence/compute-gpu-twins-s10-vulkan.json, -s10-gles.json): cloth_gpu_parity_vulkan (lavapipe) and cloth_gpu_parity_gles (llvmpipe) PASS: wind 0.07 mm,
wind into sphere 0.08 mm, wind into capsule 1.4 mm max / 0.08 mm RMS, dense 48x48 0.25 mm; negative 26 mm; sleep
asleep + wake. aiverse_cloth_tests, _sleep_, _lod_, _render_, _gpu_tests PASS; aiverse_cloth_demo builds.
Finding while tuning: scenes that start inside a collider or with a 0.1 m pin jump on 48x48 are chaotic (rounding
grows to cm), so the scenes avoid them (comment in the fixture).
NOT RUN: Metal (new body never compiled by the Metal compiler), Android, Mac quick gate, cloth demo on a window.

Next: Mac gate (cloth_gpu_parity_metal needs -DAIVERSE_ENABLE_CLOTH=ON -DAIVERSE_SPATIUM_METAL_GPU_TESTS=ON).

Fix forward (Mac quick gate on main 04fad0a4: cloth_gpu_parity_metal crashed in the full run with
`-[NSTaggedPointerString width]` in MetalDevice::beginFrameInternal; alone it passed). Cause: engine/cloth is a
subdirectory, and the top-level `-fobjc-arc` source property for engine/gfx/metal/GfxMetal.mm is directory-scoped, so
the cloth runner compiled the backend without ARC: it did not retain the CAMetalLayer, which the ARC runner may
release after its last use. engine/cloth/CMakeLists.txt now sets `-fobjc-arc` on GfxMetal.mm for this directory, and
the cloth / bake Metal runners hold the layer with `objc_precise_lifetime`. Not reproducible here (no Metal); needs
the Mac gate.
