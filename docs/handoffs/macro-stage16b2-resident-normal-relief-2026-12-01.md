# MACRO Stage 16B2 — exact-generation resident normal relief

Branch: `feature/macro-microgeometry-20261130`.
Base observed before this continuation: `5070d1d3fe91dd36cd987c2c1fb22b5377f1bcde`.
The parallel Stage 16B metric Studio preview, authored height-map dependency repair and native session fixtures are retained. TerraWeave remains delegated; no terrain files changed.

## Delivered

- `Model.cpp`: certify the weak uploaded pixel generation only for exact full-size uncompressed RGBA8 upload. Cache borrowers inherit actual owner identity as before. Compressed/HDR/virtualized paths do not certify approximate decoded pixels.
- `MacroResidentNormalBake.h`: opt-in asset preparation for explicitly authored periodic normalMap + normal/granular MACRO2/3 material layers. Native format/extent, source name, lease and actual CPU generation checks. Reuse matching resident or pending signed RG16-in-RGBA8 relief before attempting a new solve, including after CPU eviction. Use the existing normal solver; never read back a GPU texture or guess a generation from a new file decode.
- Enforce existing 32-derived-image and 1 Mi-texel per-Model limits over both resident and pending charts. Compatible nonphysical material edits can reuse the same chart.
- `ModelImageUploadTransaction.h`: exclusive derived image staging, reserved internal names, native optional allocation fallback when the device is healthy, existing commit/rollback ownership and material revision update. Derived images cannot enter ordinary file/graph adoption by internal name.
- `GameView.h`, `GameLook.cpp`: delegate at the existing appearance authoring boundary. Explicit authored normal sources use the bounded shared CPU decode cache; initial material choices publish the derived index after their local transaction commits, strict reload stages it into the outer transaction. No new geometry or gameplay/ECS state.
- `tests/render/macro_material.cpp`: resident bake parity, lease/source refusal, generation expiry and exact generation replacement cases.

## Source commits

- `53ac41d90cc85257206255dd07ececa5fc1e04d7` — exact upload provenance.
- `7568ff4844b689d3b38e3e6fad4d88e6c42f550e` — transactional derived image staging.
- `fcf1d7b978a7439d884c31c61505b1c35ce27c30` — resident bake adapter.
- `0844ed88e4b70f033488b3e458216a7e64c767ff`, `94b137e3b9be872ce6fdabb672a983551d4d43e8` — existing appearance host integration.
- `7f3d30c3c8108425211fec293640cbc3a259bfb3` — borrowed lease guard.
- `4aba607aa2c38fc269a7d767c312f517413d6bf2` — repository fixture.
- `580726079f41ca40e9c74daf573e77b2c209e156` — exclusive derived staging shape/adoption guards.

## Actual verification

Copied exact repository sources into an isolated local C++20 harness.
FNV-1a verified:
- MacroResidentNormalBake.h: 6881 bytes, 3166627800.
- MacroNormal.cpp: 8264 bytes, 2260739332.
- MacroNormal.h: 1849 bytes, 1936222276.
- MacroMaterialBlock.h: 4374 bytes, 2289351135.

Real normal solver and resident helper compiled with clang++ -std=c++20 -Wall -Wextra -Werror -O2. Minimal Model/Math/RHI and image transaction recording scaffolding was used; not the real engine transaction or GPU device.

Final isolated execution: PASS — 500 real normal solves, 138159 encoded texels compared against the direct solver output, 5001 refusal cases, 1032 simulated derived stages and 1000 exact reuse cases. Covers pending normal/source generation, cache eviction, different generation/metric, unsupported source, allocation refusal and combined resident/pending count limit. An initial harness cap assertion failed because the test repeated an already existing normal scale; corrected the fixture to use 32 unique scales and reran successfully. No source change was needed for that assertion.

Repository fixture authored, NOT RUN in a full checkout. Full engine/Studio compilation, CTest, catalog check/generate, feature audit, real image transaction abort/commit, Metal/Vulkan preview and runtime execution, visual quality/performance and merge gate NOT RUN.

## Scope and next

The new path deliberately requires the same resolved authoring layer to supply both the normalMap and compatible MACRO profile. Separate later layers, other material hosts, unsupported formats, unavailable original CPU generations and failed optional uploads may retain the existing fallback. This is safe bounded source integration, not universal resident material baking. Do not claim real hardware readiness from the isolated harness.

Proceed with Stage 17 adaptive coverage, GPU budget, scratch throughput and profiling without waiting for delegated TerraWeave. Final Stage 18 native acceptance and merge remain pending.

Focused configured Mac build:
```sh
cmake --build $BUILD_VOLUME/AIVERSE-builds/macro --config Release --target aiverse_macro_material_tests aiverse_studio_macro_material_patch_tests
ctest --test-dir $BUILD_VOLUME/AIVERSE-builds/macro -C Release -R '^(macro_material|appearance_authoring|studio_macro_material_patch|studio_material_schema|studio_session)$' --output-on-failure
python3 tools/skills/catalog.py check
```
The Studio targets require the existing Studio/test build options.
