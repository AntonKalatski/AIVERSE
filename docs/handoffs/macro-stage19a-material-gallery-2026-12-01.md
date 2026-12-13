# MACRO Stage 19A — Full-HD material gallery

Branch: `feature/macro-microgeometry-20261130`; parent: `11af562ca4c532c5f6424a5ca8e03e9a8720e258`.

## Delivered
Stage 19A adds an opt-in native Full-HD procedural material review fixture: sand/concrete/rust use granular composite, stone/wood use normal-derived continuous relief. Distinct periodic generated sRGB albedo, tangent normal and metallic/roughness textures, real resident normal solve and exact uploaded-generation publication; two matched native off/auto renders at four poses per swatch (front overview, oblique/raking, extreme close and unsupported grazing). Actual HDR/depth and coverage checks; exact native capture PNGs, source map previews and CSV. No change to production shaders/runtime, no external photogrammetry or quality/performance signoff. New native compile/run NOT RUN.

The prior sampled zoom parity acceptance is recorded separately in Stage 18B3b.
This fixture measures actual rendered pixels with controlled procedural material
swatches, not supplied photographic references or a perceptual quality rating.
No changes to renderer source, ECS, asset schema or normal/height ownership.

- 5 distinct procedural materials; 64x64 periodic source maps. 3 granular
  composite and 2 continuous-relief profiles. Each uses the existing normal
  generation, resident bake transaction and texture owner.
- Four views (overview, oblique, extreme macro and unsupported grazing)
  with varied directional lighting at fixed 1920x1080 extent.
- 40 native PNGs, 20 source preview PNGs, metrics.csv with 20 matched rows.
  No raw HDR/depth files; numeric comparison is performed on readbacks.
- Require expected logical tier, finite HDR, identical coverage, no depth
  behind source beyond two float32 ULPs. Require visible HDR and positive
  relief for supported views; no greater-than-two-ULP advance for grazing.
- Independent CTest gallery name for Metal and Vulkan using same material
  executable. Optional focused runner --gallery, strict per-case JUnit markers.
  Existing material acceptance unchanged.

## Mac targeted gallery run
Use clean detached worktree from Stage 18B3b, not the conflicted checkout.
```sh
bash <<'BASH'
set -euo pipefail
SRC=$BUILD_VOLUME/AIVERSE-macro-stage18b3b-clean
BUILD=$BUILD_VOLUME/AIVERSE-builds/macro-stage18b3b-clean
BRANCH=feature/macro-microgeometry-20261130
cd "$SRC"
test -z "$(git status --porcelain)"
git fetch origin "$BRANCH"
git checkout --detach FETCH_HEAD
test -z "$(git status --porcelain)"
cmake -S . -B "$BUILD" -DAIVERSE_MACRO_GPU_TESTS=ON
cmake --build "$BUILD" --config Release --parallel 8 --target aiverse_macro_renderer_materials_metal
ctest --test-dir "$BUILD" -C Release -R '^macro_renderer_gallery_metal$' -V --output-on-failure --no-tests=error
python3 tools/macro/test_verify_ctest.py
python3 tools/skills/catalog.py check
tar -czf "$BUILD/macro-gallery-review.tar.gz" -C "$BUILD" macro-gallery-metal-captures
echo "PASS: $BUILD/macro-gallery-review.tar.gz"
BASH
```

## Limitations
New source/test integration not compiled or executed by the authoring agent.
Procedural source maps are intentionally small; MACRO appearance remains
the existing isotropic chart/grain detail and ellipsoid primitive. No
claim of natural grain arrangement, anisotropic analytic fibres, contact
shadow correctness or photorealism. Full-HD image review and physical
Vulkan remain pending; no merge to main, release_ready=false.

## Changed paths
- `tests/render/MacroMaterialGallery.h`
- `tests/render/macro_renderer_materials_metal.cpp`
- `CMakeLists.txt`
- `tools/macro/acceptance.py`
- `tools/macro/verify_ctest.py`
- `tools/macro/test_verify_ctest.py`
- `docs/macro.md`
- `skills/visuals/aiverse-macro/SKILL.md`
- `docs/features/macro-microgeometry.json`
- `docs/handoffs/macro-stage19a-material-gallery-2026-12-01.md`

## User-reported native Metal gallery — PASS

User-reported Stage 19A targeted Metal gallery PASS 1/1 at requested 9d44939a (7.52 s wall, 7.49 s test time, not measured GPU scope). All 20 matched Full-HD views completed; wood grazing covered 2073600, changed 2073577, nearer 0, backUlps 1. Evidence parser 8/8 OK (0.034 s), catalog 310 skills validated. The Full-HD archive has not been supplied; no visual-quality acceptance or Vulkan run claimed.
