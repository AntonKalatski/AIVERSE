# MACRO Stage 11 — continuous normal relief oracle and stable hit gradients

Branch: `feature/macro-microgeometry-20261130`.
Stage 10 base: `408bfe8d16ea000687463dd821be86d5deecd56e`.

## Commits and files
- `43c62b431c4652f8159e18b57a7ba01bd4aba88c`,
  `4cb16c35b9e36cc01c4b6460cdbd0d83262203e3`:
  engine/render/MacroReliefRay.h.
- `bffbb92395ece58c1e82fe65c02a58e7fd5055b6`:
  engine/render/MacroAnalyticShaders.h.
- `0edd064b7266572f3134fc3f218aa4eebd5d4660`:
  tests/render/macro_scene.cpp.
- `b0df22dabdf72246678f4cb7d4c08e56e85e55c9`:
  tests/render/macro_analytic.cpp.
- `2d3e6a751c4f6782bfb7cc5903022921f6a66162`:
  docs/macro.md.
- `04b117b73ef622b74657f92acdada0863035ab40`:
  skills/visuals/aiverse-macro/SKILL.md.
- `4df0d705ade4cc4fa81876f54c2b76ee025d8ffa`:
  docs/devlog/systems.json (existing roadmap item stays in-progress).
- `8296ad7ab4fec0a8c2a61f38b3f5135cc1cf599c`:
  docs/features/macro-microgeometry.json.

## Delivered
- Allocation-free CPU reference for continuous periodic texel-centred
  bilinear height intersection using the existing NormalHeightTile from
  normal integration / explicit height. No second bake or texture owner.
  Traverse cells; solve quadratic within each ray interval; retain the
  nearest positive hit before the eye. Return hit UV, metric displacement,
  geometric normal, visibility and visited-cell count.
- Public ReliefRay, ReliefRayHit, ReliefRayStatus and
  intersectContinuousRelief API. Positive-only depth policy preserves base
  coverage; unresolved texels, macro1 and grazing views miss; invalid
  and budget-limited results preserve the output and require fallback.
  Default cell budget 64; maximum 4096. Bilinear gradient discontinuities
  at cell boundaries are expected. Source tile must match material metric
  and displacement bounds; validates the traversed cells.
- Existing analytical grain GLSL/MSL permutation uses pre-hit UV
  derivatives widened by the analytical hit footprint for the procedural
  chart and PBR texture lookups (base, mask, normal, MR, AO, emissive).
  Prevents cross-grain hit UV discontinuities from selecting unrelated
  texture mips. Atomic source injection/fallback retained.
- No changed material serialization, GPU U6 ABI (112 bytes), texture
  slots, ECS authority, source mesh/STRATA ownership or new dependencies.

## Evidence and blockers
Static source inspection via GitHub: all 12 new GLSL/MSL string anchors
were found exactly once after primary UV substitution in ModelShaders.h.
This is NOT native compilation or execution. Added CPU and source test
fixtures for normal/height intersections, quadratic roots, periodic UVs,
budget and miss behavior, and stable shader gradients. Executable C++,
GLSL/MSL compilation, GPU, performance, visual captures, skill catalog
generation/check, feature audit and merged-tree Mac quick gate: NOT RUN.
No full checkout in this environment; git ls-remote failed DNS resolution
for github.com; no native Metal device available. No verified CI evidence,
no real capture or devlog publication. Existing feature roadmap remained
in-progress; its Stage 11 note and manifest were updated after code rather
than in a separate pre-implementation commit. Do not mark the feature ready.

Focused local verification for the existing compatible BUILD_VOLUME build:
```sh
cmake --build $BUILD_VOLUME/AIVERSE-builds/macro --config Release --target aiverse_macro_scene_tests aiverse_macro_analytic_tests aiverse_macro_appearance_shaders_tests
ctest --test-dir $BUILD_VOLUME/AIVERSE-builds/macro -C Release -R '^macro_(scene|analytic|appearance_shaders)$' --output-on-failure
python3 tools/skills/catalog.py check
```

## Next
Stage 12: integrate continuous height resources through the existing
material/texture owner and the analytical PBR runtime. Establish a
device-independent bounded GPU ray kernel with CPU parity and real depth
tests; compose continuous substrate and grain hits without double
displacement/normal application. Then wire multi-sample screen coverage
and tiled resolve, material-specific microstructure, STRATA and auxiliary
passes, Studio/MCP and real Metal/Vulkan visual/performance evidence.
No continuous GPU height path or full point resolve is implemented here.
No main merge. Candidate 3.2.0 notes after acceptance: continuous
normal-derived relief and stable macro texture filtering.
