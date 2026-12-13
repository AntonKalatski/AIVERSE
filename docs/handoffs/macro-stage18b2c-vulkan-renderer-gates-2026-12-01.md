# MACRO Stage 18B2c — native Vulkan scene/depth gates

Branch: `feature/macro-microgeometry-20261130`; observed parent: `c73bd13fdeb4dd67a8442d6e4179fa8625520cdc`.

## Verified historical evidence
User-reported targeted Stage 18B2b2 run for requested c73bd13f: strata_portable PASS 1.06 s, dedicated Metal PASS 1.46 s, pooled Metal PASS 10.23 s; 3/3, total 12.79 s, Apple M3 Ultra, zero pipeline failures. Combined derived relief and exact parent/leaf native parity and local replay PASS in both allocation modes. No revision stamp, raw JUnit or PNGs supplied.
Both modes passed 9216/9216 nearer Macro2 pixels, 307 additional Macro3 pixels,
4096/16384 samples, 900/899 HDR pixel changes, 8192 outside preserved. Combined
parent 900/899, leaves 890/889; granular parent/leaf 455/440. This is supplied
log evidence, not an independently executed native run or a release signoff.

## Delivered
- Diagnostic Vulkan D32 readback: exact format/extent, sampled-depth layout
  restored, same existing texture-read queue/fence/loss completion owner.
  Transfer source usage admitted only for compatible single-sample 2D
  render targets. Refuse nonstored, non-D32, invalid or active-pass reads.
- Real Vulkan renderer and material test targets reuse Metal fixtures; strict
  native D32 clear probe plus real HDR/depth, local tile and exact portable
  STRATA parity. No weakened oracle or artificial depth substitute.
- Dedicated source is explicitly authored for that fixture; portable
  frontier projection uses real backend clip convention.
- Focused runner includes strata_portable and Vulkan production tests;
  JUnit evidence requires exact scene/material markers, not exit 0 alone.
- Updated docs, feature manifest, skill, previous handoff.

## Targeted Vulkan run (Linux or desktop Vulkan-enabled build)
```sh
cmake -S . -B /path/to/external/macro-vulkan -DAIVERSE_BUILD_TESTS=ON -DAIVERSE_VULKAN=ON -DAIVERSE_MACRO_GPU_TESTS=ON -DCMAKE_BUILD_TYPE=Release
cmake --build /path/to/external/macro-vulkan --config Release --parallel 8 --target aiverse_macro_renderer_vulkan aiverse_macro_renderer_materials_vulkan
ctest --test-dir /path/to/external/macro-vulkan -C Release -R '^macro_renderer(_materials)?_vulkan$' -V --output-on-failure --no-tests=error
```

## Next Mac full focused run
```sh
cd $BUILD_VOLUME/AIVERSE-macro-stage18
git pull --ff-only origin feature/macro-microgeometry-20261130
python3 tools/macro/acceptance.py $BUILD_VOLUME/AIVERSE-builds/macro-stage18 --backend metal --jobs 8
```

## Changed paths
- `engine/gfx/vulkan/VkDevice.h`
- `engine/gfx/vulkan/VkResources.cpp`
- `engine/gfx/Gfx.h`
- `tests/render/macro_renderer_metal.cpp`
- `tests/render/macro_renderer_materials_metal.cpp`
- `CMakeLists.txt`
- `tools/macro/acceptance.py`
- `tools/macro/verify_ctest.py`
- `tools/macro/test_verify_ctest.py`
- `docs/macro.md`
- `skills/visuals/aiverse-macro/SKILL.md`
- `docs/features/macro-microgeometry.json`
- `docs/handoffs/macro-stage18b2b2-source-image-alias-2026-12-01.md`
- `docs/handoffs/macro-stage18b2c-vulkan-renderer-gates-2026-12-01.md`

## Limitations
New source/test integration not compiled or executed here. D32 native
transfer support is required for strict Vulkan evidence; other depth formats
remain unsupported rather than being silently converted. Vulkan material
fixture uses dedicated CPU-selected portable STRATA, not Vulkan GPU-authored
indirect or simplified/streaming parity. No physical Vulkan device claim
from software execution. Automatic distance-based logical tier switching
is not established by authored cap fixtures. Visual review, full focused
report on current revision, other platform checks and merge audit pending.
release_ready=false; no main merge.

## User-reported full Metal focused acceptance — PASS

User-reported revision-stamped full Metal focused acceptance PASS at e5f88fa272f1, source_identity PASS, Studio 4/4 (material schema 0.19 s, MACRO patch 1.02 s, PBR adapter 4.50 s, session 22.64 s; total 22.67 s). Evidence directory macro-e5f88fa272f1-20261201T112138Z-9_febee4. Raw JUnit and images not supplied; Vulkan not run.
