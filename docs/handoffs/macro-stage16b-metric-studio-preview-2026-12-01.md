# MACRO Stage 16B — metric Studio preview and material dependency integration

Branch: `feature/macro-microgeometry-20261130`.
Observed starting HEAD: `57dab499c0646906bdf3908740e0d5c8dd64a461`.
The Stage 16A authoring/docs work also advanced concurrently; changes
were made against the latest fetched blob SHA, without resetting it.
TerraWeave integration delegated; no terrain files modified.
No merge to main.

## Delivered

- Preserve compatible imported derived height across nonphysical
  material edits. Actual renderer source generation/metric/normalScale
  checks still determine admission. Explicit invalid library profiles
  disable stale active MACRO. Existing base inheritance is unchanged.
- Complete existing Studio typed material draft integration: normalize
  mode switching, remove incompatible hidden pending height field, use
  inherited nearest block in properties/dependency view, allow 1..64
  safe flat material fields in one existing native transaction.
- Height map is an explicit dependency input. Native reference
  discovery and legacy/indexed material path repair include nested
  aiverseMacro.heightTexture even when the profile is disabled.
- `StudioMacroMaterialPreview.h`: canonical metric X/-Z UV chart,
  real authored normal/height images via existing asset loader,
  bounded pre-upload normal relief preparation on a private Model.
  Preview uses ordinary two-triangle plane, not a microgeometry mesh.
- `StudioScene`: enabled MACRO material preview uses the existing
  native material viewport, dedicated PRISMA HDR owner and optional
  Renderer3D local tiles; ordinary sphere is restored when off.
  Preview-only camera clamp 10 micrometres and adapted near plane;
  no claim of achieved visual resolution. Preview diagnostics/fallback
  retained. No modification of terrain integration or map render policy.
- Tests added for native library apply/disable/inheritance, actual
  Studio session GUID save and invalid patch rollback, uint64 seed,
  typed draft mode switches, saved material roundtrip and preview metric
  normal bake. Full repository fixtures have not been compiled/run.

## Relevant commits

- `362cab265ee8e18ce50db65c815ba28ad5a478af`, `9e00441ed8757eda4407a189a1ca9052b5165ec2`: compatible relief and invalid-profile fallback.
- `6276083b6c4133cbbd6a67ca6f7eeb1488e0d197`, `830967e144adf08c36b181917d611b7361d9d07e`, `77826f92dfe053b093965a2ebfcae392367f6ad4`, `e6fcb9a577ea9b70817268931a5c548490434868`, `a33bfa6be5173e2946c4532e4fdf1b5b47032b69`: draft and asset dependencies.
- `7ca413ab34cdd5c8a315788d54d3d06c095a83e2`, `1473070a8653ed9bb80e7a034b00cd8912ea65f7`, `4a16530f93cb36f5551cc6db1e8c0d1a0627c104`, `d899c8ee297f6b5aea38f528b12a6e5e01885648`, `fd8d3ec4eee481f7c00a7b97fde96b296272ea43`: metric preview.
- `11eb7277597ae5a931270927b3a809994301a4ff`: native patch bound.
- `c76468d67b876b88344f2fcbc5da303557b5d108`, `caa14229990fa5df41590bfb47cb0f8f9c72c79e`, `972b754db5d47add1ba48168e3ae1dcb5e812019`, `5070d1d3fe91dd36cd987c2c1fb22b5377f1bcde`: repository fixtures.

## Actual verification

Isolated Linux container; copied exact native source:
- MacroMaterialBlock.h 4374 bytes FNV-1a 2289351135.
- MacroMaterialAuthoring.h 5515 bytes FNV-1a 436145304.
- StudioMacroMaterialPatch.h 5608 bytes FNV-1a 1315046671.
- parseMaterialProfile excerpt 4457 bytes FNV-1a 2185896292.

```sh
cd /tmp/macro16a/native
clang++ -std=c++20 -Wall -Wextra -Werror -O2 -I. check.cpp -ljson-c -o check
./check
```

PASS: 4000 exact randomized uint64 seeds, 16000 valid mode/profile
patch transitions, 32000 rejected invalid patches, 8000 resolver
attempts (valid and deliberately invalid). Checks actual source
validation/merge/seed transport/derived-index retention with a minimal
Model/Json adapter backed by json-c, NOT the engine's full JSON or
native Studio implementation. The initial local test stub needed a
switch scope fix; copied parser whitespace corrected and hash verified
before final successful run.

TypeScript: exact current record/inheritance/field-selection excerpt
2855 bytes FNV-1a 908882396 and editMaterialDraft excerpt 271 bytes
FNV-1a 4190900135. Isolated prior test scaffold, not full Studio bundle:
```sh
cd /tmp/macro16a
node --experimental-strip-types check.mjs
tsc --strict --noEmit --target es2022 logic.ts
```
PASS: 1000 exact uint64 seeds, 4000 mode visibility cases, 3000
draft mode transitions, 1000 native-base precedence checks.
TypeScript strict noEmit PASS.

Full engine build, full Studio TS/Vite, repository CTest, live Studio
bridge save/relocation, actual Metal/Vulkan material preview, visual
zoom/pan capture, catalog check/generate, feature audit, timing,
main merge NOT RUN. The newly authored native fixtures are not
evidence of completed native execution.

## Remaining

Fresh normal-derived project material overrides on already-uploaded
Models need an asset-owner CPU bake/publication contract; do not
rebake or read back GPU-resident normal data in the draw path. Studio
uses unpublished CPU sample data and is a separate compatible path.
Full visual/asset lifecycle acceptance and broad shader support pending.
Stage 17: optimize bounded tile throughput/adaptive GPU budgets and
memory. Stage 18: full native QA and merge. Keep delegated TerraWeave
out of these changes.

Focused configured Studio build (Mac, BUILD_VOLUME):
```sh
cmake --build $BUILD_VOLUME/AIVERSE-builds/macro --config Release --target aiverse_studio aiverse_studio_pbr_adapter_tests aiverse_studio_session_tests
ctest --test-dir $BUILD_VOLUME/AIVERSE-builds/macro -C Release -R '^studio_(material_schema|pbr_adapter|session)$' --output-on-failure
python3 tools/skills/catalog.py check
```
Use a build configured with Studio HTML5 and tests enabled.
