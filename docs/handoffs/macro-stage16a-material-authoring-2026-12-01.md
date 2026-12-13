# MACRO Stage 16A — shared material authoring and Studio inspector

Branch: `feature/macro-microgeometry-20261130`.
Base: `0010a146c28dd63013151f961ba5511281093b78` (15D2).
Source head observed before handoff: `e6fcb9a577ea9b70817268931a5c548490434868`.
TerraWeave integration remains delegated; no terrain files changed by this stage.

## Delivered

- `engine/render/MacroMaterialAuthoring.h` adds a strict version-1
  library profile validator and transactional apply adapter using the
  existing MACRO parser/physical parameters. Project heightTexture is a
  relative image path; no raw runtime index or glTF textureInfo. Reject
  invalid paths, unknown fields, wrong version and out-of-bounds coupled
  fields before requesting a height image. Disabled profiles may retain
  validated dormant parameters. The runtime adapter requires an existing
  normal index when enabled, resolves the explicit height through the
  owning texture callback and invalidates derived height after an override.
- `AppearanceAuthoringService.h` and `MaterialOps.cpp` extend the shared
  material path and existing MCP material_set/material_apply operations.
  No genre-specific logic or GPU allocation in the validation adapter.
- `StudioMacroMaterialPatch.h`, `StudioSession.cpp`: validate and merge
  flat whitelisted fields as one nested block; resolve inherited profile
  first, then apply coupled edits together; height asset GUID resolves via
  the existing picker/catalog. Browser seed transport uses decimal text.
  Native material_set remains authoritative for the write.
- HTML5 material schema: 20 fields, existing PropertyField controls,
  physical units, modes off/normal/normalHeight/granular and detail cap
  MACRO1–3. Existing inspector gets collapsible geometry/grain/appearance
  sections and mode-dependent visibility, not another window. Parallel
  branch corrections for inherited values, switching drafts and height
  dependency display are retained.
- Source fixtures for shared appearance authoring, native Studio patch
  validation, and web schema. New CTest `studio_macro_material_patch`
  is registered in the existing Studio test configuration.

## Commits

- `8a3afa841d4ef78b8b92b4eb7fe851bcb4b9f2a3` — shared profile adapter.
- `ef676794962b9683c89e6bf432c8241e757c41da`,
  `398be29b2f7e8caa29109bfdbbd76a434ee05a6c` — library/runtime/MCP authoring.
- `650fce167ddf7032700cbb6cd3441b3436014a5b`,
  `045d8b61760935e93295f05aaa0a399562da33f5` — native Studio patch.
- `1846a9229393c035773e2abd8f00b09bd6773730`,
  `57dab499c0646906bdf3908740e0d5c8dd64a461`,
  `ce2e8cf0807a2af2137a9071f834622177d6de4c`,
  `cad1c6f583185ba6076f37f3f9b7defd66276b62` — Studio schema/UI.
- `daeaeb442528ccfdf2737811a3279cc977bf7ec0`,
  `2f10b20762b830504852a4aad025d10b8534cf96`,
  `72aea9fdf0486a318b6de58b5c4a8e8574a02b54`,
  `4fa5bd81639b5edb87329bdb7ac364eb867ec403` — fixtures.
- Parallel updates observed at `6276083b6c4133cbbd6a67ca6f7eeb1488e0d197`,
  `830967e144adf08c36b181917d611b7361d9d07e`,
  `e6fcb9a577ea9b70817268931a5c548490434868`; retain these changes.

## Actual verification

Static cross-check of repository MACRO keys at `4fa5bd816`: 20 unique keys
match native allowlist, web field declarations and defaults exactly (PASS).

Copied 4510 characters of the then-current TypeScript schema logic
(exact excerpt FNV-1a 3623644824), verified hash, then appended minimal
typed test scaffolding for field metadata/defaults and ordinary PBR read.
Ran `tsc --strict --noEmit --target es2022 --module esnext logic.ts`
and `node --experimental-strip-types check.mjs` under Node v22.16.0.
PASS: 1000 distinct exact decimal uint64 seeds, 4000 mode visibility
cases, inherited profile, explicit off, cycle guard, and patch filtering.
This checks exact extracted logic with scaffolding, not the complete
Studio web application. The later parallel corrections were not
included in that isolated run.

Repository C++/web fixtures authored, not run in full checkout.
Full native compile/link, Studio tsc/Vite build, CTest, catalog
check/generate, feature audit, live material save/reopen, GPU preview,
real Metal/Vulkan, measured performance and main merge NOT RUN.

## Remaining

Stage 16B: finish GPU preview/readiness, safe preparation of derived
normal relief for library overrides, and exact asset-dependency lifecycle.
Existing material loaders may already have uploaded/evicted CPU normal
pixels, so the shared authoring adapter deliberately does not pretend
to bake relief at runtime. Unsupported combinations retain fallback.
Verify real saved profile roundtrip and preview before marking Studio
acceptance complete. Stages 17 and 18 remain adaptive throughput and
full QA/merge. Do not edit terrain-owned implementation.

Focused Mac build (existing configured build must enable Studio/tests):

```sh
cmake --build $BUILD_VOLUME/AIVERSE-builds/macro --config Release --target aiverse_studio_macro_material_patch_tests
ctest --test-dir $BUILD_VOLUME/AIVERSE-builds/macro -C Release -R '^(studio_macro_material_patch|studio_material_schema|appearance_authoring)$' --output-on-failure
python3 tools/skills/catalog.py check
```
