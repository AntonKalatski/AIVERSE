# MACRO Stage 19B2 — faceted grain layout

Branch: `feature/macro-microgeometry-20261130`; parent: `b95fe02922f2bd0fd60b232de23703f2a66bb2f2`.

## State on entry
Stage 19A Metal gallery was reported PASS. Stage 19B1 Layout 2 source was
published; no subsequent test output or Full-HD gallery archive supplied.
Do not promote Layout 2 or 3 to verified hardware status.

## Delivered
Stage 19B2: opt-in grain.layoutVersion=3 extends varied layout 2 with a convex rounded-facet grain, the intersection of the unit ellipsoid and five deterministic per-cell half-spaces. In normalized ellipsoid coordinates four oblique upper planes have offsets .68–.92 and one top plane .72–.96. Clip the complete ray interval; active exit gradient produces the actual surface normal, transformed by inverse radii and in-plane orientation. Entire grain stays within original ellipsoid, preserving max radius, displacement envelope and 64-cell candidate cap. Five extra bounded plane tests per intersecting layout3 candidate; no mesh, textures, new GPU ABI bytes, or per-grain persistent allocation. Layout1/2 remain authored options; version3 uses the same canonical sites as version2. CPU geometry and shader-source assertions, native standalone/anchored repeat/local/STRATA parity, additional layout3 Full-HD A/B captures. Stage19B1 and 19B2 compile/native results not supplied or executed in this authoring turn.

The layout3 shape is a convex subset of the original ellipsoid.
The five fixed unit plane normals are (+/−0.8,0,0.6), (0,+/−0.8,0.6)
and (0,0,1). Offsets are hashed per canonical cell. For each ray,
intersect the unit sphere, clip lower/upper parametric bounds against
all planes, reject disjoint/invalid intervals and take the farthest
valid positive upper-surface hit along the toward-camera ray.
Transform the active sphere or plane gradient to physical tangent
space. This retains the existing no-depth-behind-source and finite
displacement rules, not an additive layer or a new persistent mesh.

Layout 3 is selected by existing version-1 JSON material field
`aiverseMacro.grain.layoutVersion` set to 3; old 1 and 2 remain valid.
Studio inspector now allows 1–3. Existing exact GPU batch hash/equality
from 19B1 includes layoutVersion, so no change required there.

## New checks
- CPU: same sites as layout2, exact top-plane hit, oblique/vertical ray
  containment, active boundary, no farther point inside, valid misses,
  actual faceted analytical grain centre, batch identity and U6.
- Shader source assertions for GLSL/MSL clipping and bounds.
- Real standalone and composite, native/local, deterministic repeat,
  dedicated/pooled STRATA parent/leaf parity.
- Full-HD: retain 20 base/legacy pairs, 12 layout2 comparisons and add
  12 layout3 vs layout2 comparisons. Preserve all earlier gallery gates;
  require changed HDR/depth in supported overview, identical grazing
  fallback, coverage and bounded backward depth. 64 rendered PNGs,
  20 source PNGs, three CSVs.
- Evidence parser refuses omitted or duplicated layout3 markers.

## Targeted Mac run
```sh
bash <<'BASH'
set -euo pipefail
SRC=$BUILD_VOLUME/AIVERSE-macro-stage18b3b-clean
BUILD=$BUILD_VOLUME/AIVERSE-builds/macro-stage18b3b-clean
cd "$SRC"
test -z "$(git status --porcelain)"
git fetch origin feature/macro-microgeometry-20261130
git checkout --detach FETCH_HEAD
test -z "$(git status --porcelain)"
cmake -S . -B "$BUILD" -DAIVERSE_MACRO_GPU_TESTS=ON
cmake --build "$BUILD" --config Release --parallel 8 --target aiverse_macro_tests aiverse_macro_analytic_tests aiverse_macro_material_tests aiverse_macro_renderer_materials_metal
ctest --test-dir "$BUILD" -C Release -R '^(macro_reference|macro_analytic|macro_material|macro_renderer_materials(_pooled)?_metal|macro_renderer_gallery_metal)$' -V --output-on-failure --no-tests=error
python3 tools/macro/test_verify_ctest.py
python3 tools/skills/catalog.py check
tar -czf "$BUILD/macro-gallery-layout3-review.tar.gz" -C "$BUILD" macro-gallery-metal-captures
echo "PASS: $BUILD/macro-gallery-layout3-review.tar.gz"
BASH
```

## Limitations and next
No compiler/GPU execution or gallery image review performed in this turn.
The shape is a rounded clipped ellipsoid, not an arbitrary irregular mesh.
The extra plane work is bounded but has no measured performance claim.
Natural distribution, physically evaluated grain contact shadowing,
grazing enhancement, temporal/performance evaluation, Vulkan and final
merge remain open. No main merge; release_ready=false.

## Changed paths
- `engine/render/MacroMaterialBlock.h`
- `engine/render/MacroMaterial.h`
- `engine/render/Macro.cpp`
- `engine/render/MacroAppearanceShared.h`
- `engine/render/MacroAnalytic.h`
- `engine/render/MacroAnalyticShaders.h`
- `engine/render/MacroComposite.h`
- `apps/studio-web/src/panels/materialSchema.ts`
- `apps/studio-web/tests/materialSchema.test.mjs`
- `apps/studio-native/tests/StudioMacroMaterialPatchTests.cpp`
- `tests/render/macro_material.cpp`
- `tests/render/macro_analytic.cpp`
- `tests/render/macro_renderer_materials_metal.cpp`
- `tools/macro/verify_ctest.py`
- `tools/macro/test_verify_ctest.py`
- `docs/macro.md`
- `skills/visuals/aiverse-macro/SKILL.md`
- `docs/features/macro-microgeometry.json`
- `docs/handoffs/macro-stage19b2-faceted-grains-2026-12-01.md`
