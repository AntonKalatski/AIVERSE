# MACRO Stage 12 — explicit height GPU relief

Branch: `feature/macro-microgeometry-20261130`.
Base: `dc600f1b8d8bac6f07a7be95fed4ea1edb0faece` (Stage 11).
Implementation and verification-source range:
`dc600f1b8d8bac6f07a7be95fed4ea1edb0faece..ff44700e738baf600e022c220dd4841eb659b011`.
Several updates appeared from concurrent work on the same feature branch; the
Stage 12 code was retained and augmented, not replaced with a parallel implementation.

## Delivered
- MacroAnalytic.h: explicit-height profile predicate and material equivalence.
- MacroReliefGpu.h: existing Model image resolution, resident texture format/
  extent checks, height uniforms in the existing 112-byte U6, texture slot 13.
- MacroReliefShaders.h: bounded 64-cell periodic bilinear quadratic traversal,
  nearest positive hit before the eye, precision/footprint fade, original
  coverage on miss or exhaustion. Shared analytic PBR depth/gradient injection.
  Preserve authored normal-map shading at the hit UV; no second slope or grain
  pigment. Periodic wrapping biases into nonnegative integer remainder range.
- Renderer3D.h / Renderer3DModels.cpp: independent guarded mode 3, slot-budget
  and resource admission, pre-bind camera/texture validation, colour/base
  fallback. Existing RHI ownership only; no new allocation or texture readback.
- GpuMaterialState.h: height profile and resolved texture participate in material
  equality/hash; unsupported ICB route excluded. Model.cpp: height source treated
  as linear data for alpha-coverage mip preparation. ModelVirtualTextureFallback.h:
  reject reducing an image that is also referenced as an authored MACRO height map.
- tests/render/macro_analytic.cpp: resource/ABI/material grouping and source
  fixtures, optional GLSL ES/GL33/Vulkan compiler permutations.
- docs/macro.md, registered skill, roadmap, manifest updated.

Key commits:
- `daa21e81d9a1e3ae89a0e499f4c8ef559c7b8f69`: roadmap planning.
- `619d83ff820eac46edf4f455471dcb6d86064bf6`: initial Stage 12 manifest.
- `52886de978d832c0b1b607642278fc76eff7577a`: Renderer3D integration.
- `487a97b198122d2e80f7f9a192a0b232f3bae656`: test fixtures.
- `3482d4366f0c1d51a779643fcaa233193eb57cb5`: portable periodic wrapping.
- `dd174a432f2ccf55355926c5f90db301fc86fbd7`: depth-input preflight.
- `94a688c0758ac45854f4f58d9dc25f1e92d93c90`,
  `67c3587eba9aa7a2de8144236352dd10cbeb71c2`: docs and skill.
- `ff44700e738baf600e022c220dd4841eb659b011`: manifest reconciliation.

## Actual checks
Static source reconstruction in JS, reading repository files via GitHub:
11/11 new injection anchors unique; GLSL/MSL invocation switched to height
and no double-normal rotation; omitted unrelated C++ macro expansions and
MSL return rewriting. 198268 periodic cell/size arithmetic pairs matched the
canonical wrap formula (sizes 2..512, cells -65..size+65). These are NOT native
C++ or shader execution, and not hardware parity. No full checkout available
(git ls-remote failed DNS for github.com); no native Metal device.
Additional isolated GLSL compilation at `dd174a432f2ccf55355926c5f90db301fc86fbd7`:
- Copied the exact kHeightReliefGlsl body from the repository into a temporary
  fragment smoke harness; verified length 6531 bytes and FNV-1a 3274497050
  against the connector source. Stubbed only MacroRayHit, finite checks and
  main (which calls macroTraceHeight with a bound sampler).
- Executed `python /tmp/macro_stage12_egl.py` using surfaceless EGL 1.5,
  Mesa 25.0.7-2 llvmpipe (LLVM 19.1.7), OpenGL 4.5 core and OpenGL ES 3.2.
  glCompileShader returned GL_COMPILE_STATUS=1, empty log, for both
  #version 330 core and #version 300 es. No draw or pixel comparison.
- A separate source reconstruction found 37 unique replacements in the
  appearance/analytic/height injection sequence, 11 in the height wrapper.
  This does not expand all engine macros or run the C++ injector.
- Resource-format preflight `7d50e70a1889115213f478687aff428de6a378df`,
  VT protection `fcbc52c1281baad5dcf9c478488d7c8f6db03e88`;
  manifest reconciliation and isolated evidence note
  `6c100b5df339b15a9b84f6741b3231b7c2699c46`.
Full CMake/CTest, integrated PBR shader compilation, native Metal/Vulkan,
skill catalog check, feature audit, visual captures, performance, CI and
Mac merged-tree gate NOT RUN. No main merge.

Suggested focused verification in the existing compatible BUILD_VOLUME build:
```sh
cmake --build $BUILD_VOLUME/AIVERSE-builds/macro --config Release --target aiverse_macro_scene_tests aiverse_macro_analytic_tests aiverse_macro_material_tests aiverse_macro_appearance_shaders_tests
ctest --test-dir $BUILD_VOLUME/AIVERSE-builds/macro -C Release -R '^macro_(scene|analytic|material|appearance_shaders)$' --output-on-failure
python3 tools/skills/catalog.py check
```

## Next
Stage 13: normal-only and granular normal-derived height baking at asset
preparation through the existing Model/texture lifetime owner. Preserve
physical units and normal-map provenance across revisions and sharing;
avoid render-thread solving or readback. Then compose substrate and grain
hits under one displacement bound, followed by real multi-sample coverage,
tiled resolve and depth/normal/device parity.
Explicit height only in this stage. No signed recession, silhouette,
auxiliary passes, STRATA parity, automatic normal bake or combined grain
surface claimed. Do not mark the feature ready or publish synthetic captures.
