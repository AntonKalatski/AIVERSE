# MACRO Stage 18B2b2 — certified source image aliases and Metal storage modes

Branch: `feature/macro-microgeometry-20261130`; parent: `0edd9609afb91936ac7af6bf16313f691af29b60`.

## User-reported real hardware evidence (18B2b1)
Build/link PASS; Apple M3 Ultra, native CTest 355 aborted after 9.61 s.
Resident material cases PASS including Macro1, derived Macro2 (9216/9216 nearer pixels),
Macro3 composite (307/9216 additional nearer pixels), 4096/16384 encoded samples,
900/899 changed local HDR pixels, 8192 outside preserved, odd 97x95 viewport,
stale scale fallback, tier return, and camera recreation. STRATA failed only at
the original pooled assertion. Metal supportsMultiDrawIndirect requires an explicit
CPU MDI, experimental ICB or AUTO opt-in; geometry pool admission requires it.
Default dedicated source plus dedicated auxiliary index buffer is valid.

## Delivered
- Model source-only lazy epoch invalidation on mutation, move/copy replacement,
  destruction and explicit release; weak staged PortableSource proof checks
  owner thread, device, exact source revision and shutdown. No GPU ownership
  transfer; host must retain original source and retire GPU work normally.
- MACRO verifies both borrowed descriptors against the original live slots,
  then applies existing physical generation, cache lease and texture format
  checks to the original source. No blanket borrowed handle exemption.
- GeometryScene cache reuse requires live source and matching stage generation.
- Native combined parent/leaf Macro2/3 captures, local replay, unchanged depth,
  outside-tile guard, rejection of forged/stale/tampered aliases, restaging.
- Separate strict dedicated and pooled CTest cases; explicit CPU MDI capability
  and allocation assertions. Both remain conventional direct renderer draws.
- Recording CPU regression in strata_portable, including foreign device,
  source copy/destruction and stale generation rejection.

## Changed paths
- `engine/render/Model.h`
- `engine/render/Model.cpp`
- `engine/render/StrataPortableRender.h`
- `engine/render/StrataPortableRender.cpp`
- `engine/render/MacroReliefGpu.h`
- `engine/render/GeometryScene.cpp`
- `tests/render/macro_renderer_materials_metal.cpp`
- `tests/render/strata_portable.cpp`
- `CMakeLists.txt`
- `tools/macro/acceptance.py`
- `docs/macro.md`
- `skills/visuals/aiverse-macro/SKILL.md`
- `docs/features/macro-microgeometry.json`
- `docs/handoffs/macro-stage18b2b2-source-image-alias-2026-12-01.md`

## Targeted Mac run
```sh
cd $BUILD_VOLUME/AIVERSE-macro-stage18
git pull --ff-only origin feature/macro-microgeometry-20261130
cmake -S . -B $BUILD_VOLUME/AIVERSE-builds/macro-stage18 -DAIVERSE_MACRO_GPU_TESTS=ON
cmake --build $BUILD_VOLUME/AIVERSE-builds/macro-stage18 --config Release --parallel 8 --target aiverse_macro_renderer_materials_metal aiverse_strata_portable_tests
ctest --test-dir $BUILD_VOLUME/AIVERSE-builds/macro-stage18 -C Release -R '^(macro_renderer_materials(_pooled)?_metal|strata_portable)$' -V --output-on-failure --no-tests=error
```

## Verification and limitations
New source/test integration authored, not compiled or executed here. No new
GPU PASS, no automatic distance-tier claim, no Vulkan GPU-authored indirect
claim, no exact physical VRAM claim. Native source frontier test uses exact
triangles, not simplified or streamed geometry. Full focused runner, skill
catalog check, visual inspection, Vulkan acceptance and main integration
remain pending; release_ready=false. Do not merge main on this evidence alone.

## User-reported Stage 18B2b2 rerun — PASS

User-reported targeted Stage 18B2b2 run for requested c73bd13f: strata_portable PASS 1.06 s, dedicated Metal PASS 1.46 s, pooled Metal PASS 10.23 s; 3/3, total 12.79 s, Apple M3 Ultra, zero pipeline failures. Combined derived relief and exact parent/leaf native parity and local replay PASS in both allocation modes. No revision stamp, raw JUnit or PNGs supplied.
Both modes: Macro2 9216/9216 nearer pixels; Macro3 307/9216 additional nearer; 4096/16384 encoded samples, 900/899 changed HDR pixels and 8192 outside preserved. Combined parent 900/899, leaves 890/889 changed pixels. Granular parent/leaf 455/440 changed. All local failed/scratch/unsupported counts zero. This closes the targeted Metal/recording gate, not the complete release gate.
