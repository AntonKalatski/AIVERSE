# Stage 44.5f10e5f — Isolated checked LENS coarse benchmark configuration

2026-12-07; branch `feature/virtual-sun-shadow-maps`.
Base: `45525c7910031efd6c4df5d6fb45ba283993dc34`.
Implementation: `9889fa88b66b29026156a2e6322c38e6eac9a663`.

- `engine/render/SunVsmResidentRasterPolicy.h`: shared pure selection enum and benchmark policy. ExactOnly default. Existing fixed-terrain/checked/resident gates plus explicit experiment gate are required to select coarse conventional or coarse directional. Discrete camera error pixel presets 1, 2, 4, 8, 16, 32, 64. Malformed input or missing gate refuses coarse and retains exact.
- `engine/render/GeometryScene.h/.cpp`: retain nested selection type alias and existing bounded owner, expose pending logical record count separately from packet count. Not bytes or total VRAM.
- `engine/view/game/GameView.h/.cpp`: forward the explicit selection and threshold through existing checked resident eligibility; no new renderer or genre logic.
- `apps/client/GameClient.cpp`: wire experimental policy only inside the existing checked fixed-terrain LENS benchmark; normal camera, exact default and original fallback unchanged. Existing scoped render policy and post-completion detach retained. Per-view log adds owner CPU submission microseconds, packet/refusal/exhaustion counts, pending metadata records, receipt and actual encoded camera/shadow triangles, actual coarse virtual/conventional draws, checked failure and unexpected pass counters, and atlas owner/page writes. No GPU scope time or VRAM claims.
- `tests/render/strata_portable.cpp`: pure policy gate matrix, default exact and invalid mode/threshold tests. STRATA contract, skill, VSM manifest and roadmap updated.

Verification: GitHub source/API anchors and changed diff reviewed; modified JSON parsed; non-force expected-ref update succeeded. Compilation, CTest, Metal/Vulkan, actual LENS benchmark, GPU timing, catalog and feature gate NOT RUN. This is a staged unverified diagnostic opt-in, not production admission. Main unchanged and not synchronized.

Build and native gate first (configured Mac build with AIVERSE_BUILD_STRATA=ON):

```sh
cmake --build "$BUILD_DIR" --target aiverse_strata_portable_tests aiverse_sun_vsm_renderer_casters_metal --parallel
ctest --test-dir "$BUILD_DIR" --output-on-failure -R '^(strata_portable|sun_vsm_renderer_casters_metal)$'
python3 tools/skills/catalog.py check
python3 tools/agents/check_feature.py docs/features/virtual-sun-shadow-maps.json --ready
```

Build the existing GameClient target for the selected native host after the focused gate. For the existing checked fixed-terrain benchmark, retain all existing scene, terrain and LENS prerequisites. Compare exact (no extra flags), conventional and directional at fixed camera and identical scene. Additional flags for the experimental lanes:

```sh
export AIVERSE_VSM_FIXED_TERRAIN=1
export AIVERSE_VSM_CHECKED_LENS=1
export AIVERSE_VSM_CHECKED_LENS_STRATA=1
export AIVERSE_VSM_CHECKED_LENS_COARSE_EXPERIMENT=1
export AIVERSE_VSM_CHECKED_LENS_COARSE=directional
export AIVERSE_VSM_CHECKED_LENS_COARSE_PIXELS=8
export AIVERSE_LENS_LOG=1
```

Require admitted/matched original cohort, nonzero actual coarse draws, zero extra atlas writes, bounded packet/record counts, no checked draw failure/unexpected pass, correct image and safe retirement. The log is evidence only when actually produced. Next: native build/repair and actual A/B; add routed per-view GPU scope timing (no raw timeline drain), measure memory, then consider automatic cost policy only after measurements and quality checks. Production coarse remains off.
