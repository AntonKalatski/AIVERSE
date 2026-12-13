# MACRO Stage 18B3a — projected native detail admission

Branch: `feature/macro-microgeometry-20261130`; observed parent: `e5f88fa272f17ab4c98a5017e2421c101c976982`.

## User-reported evidence
User-reported revision-stamped full Metal focused acceptance PASS at e5f88fa272f1, source_identity PASS, Studio 4/4 (material schema 0.19 s, MACRO patch 1.02 s, PBR adapter 4.50 s, session 22.64 s; total 22.67 s). Evidence directory macro-e5f88fa272f1-20261201T112138Z-9_febee4. Raw JUnit and images not supplied; Vulkan not run.

## Delivered
- Allocation-free projected pixels/metre upper estimate for orthographic or
  positive-w perspective selected primitive bounds; unknown geometry or
  camera returns conservative authored admission. Explicitly opt-in metric
  UV contract, no changes to material/scene persistence.
- Native logical Base/Macro1/Macro2/Macro3 selects the existing colour,
  continuous height and analytical/composite permutations independently
  using their shader zero-contribution footprint thresholds. Per-fragment
  smooth fades, UV metric, view-angle, normal/height provenance and native
  RHI guards remain unchanged; authored maxDetail remains a hard cap.
- Batch union of routes; unknown GPU LOD/deformed source retains cap.
  Exact recorded native permutation is used by local replay; permit the
  recorded height-only subset even if granular resources are available.
  Tile sample priority/rate follows the actually encoded logical tier.
- Per-view renderer API and opt-in environment; beginScene resets policy.
  Encoded logical tier draw counts do not claim actual pixel coverage.
- Pure CPU projection/mask assertions and native material fixture for
  unchanged profile selecting all four tiers, explicit-route parity,
  local replay, retreat and cap, portable STRATA exact frontiers.
  JUnit requires all tier evidence markers.

## Targeted Mac run
```sh
cd $BUILD_VOLUME/AIVERSE-macro-stage18
git pull --ff-only origin feature/macro-microgeometry-20261130
BUILD=$BUILD_VOLUME/AIVERSE-builds/macro-stage18
cmake -S . -B "$BUILD" -DAIVERSE_MACRO_GPU_TESTS=ON
cmake --build "$BUILD" --config Release --parallel 8 --target aiverse_macro_material_tests aiverse_macro_renderer_materials_metal
ctest --test-dir "$BUILD" -C Release -R '^(macro_material|macro_renderer_materials(_pooled)?_metal)$' -V --output-on-failure --no-tests=error
python3 tools/macro/test_verify_ctest.py
python3 tools/skills/catalog.py check
```

Runtime opt-in: `AIVERSE_MACRO_AUTO_DETAIL=1`; local replay remains
separately opt-in `AIVERSE_MACRO_LOCAL_TILES=1`.

## Changed paths
- `engine/render/MacroProjectedDetail.h`
- `engine/render/Renderer3D.h`
- `engine/render/Renderer3D.cpp`
- `engine/render/Renderer3DModels.cpp`
- `tests/render/macro_material.cpp`
- `tests/render/macro_renderer_materials_metal.cpp`
- `CMakeLists.txt`
- `tools/macro/verify_ctest.py`
- `tools/macro/test_verify_ctest.py`
- `docs/macro.md`
- `skills/visuals/aiverse-macro/SKILL.md`
- `docs/features/macro-microgeometry.json`
- `docs/handoffs/macro-stage18b2c-vulkan-renderer-gates-2026-12-01.md`
- `docs/handoffs/macro-stage18b3a-projected-detail-2026-12-01.md`

## Limitations
New source/test integration not compiled or executed here. Auto admission
assumes a world-metric authored chart and is conservative per draw/batch,
not a new per-pixel tier allocator. It may keep expensive modes for mixed
batches, uncertain bounds or unsupported projections. No threshold
hysteresis, temporal image stability, measured speedup or physical Vulkan
GPU evidence claimed. New native tests use exact geometry and selected
resolutions, not a general scene or visual review. Full focused Metal rerun,
Vulkan gates and merge audit pending. release_ready=false; no main merge.

## User-reported Stage 18B3a acceptance — PASS

User-reported targeted Stage 18B3a Mac run on requested d15273ba: macro_material, macro_renderer_materials_metal and macro_renderer_materials_pooled_metal PASS 3/3, total 2.63 s (CPU 0.89 s, Metal aggregate 1.71 s, pooled 0.42 s). Seven evidence-reader tests OK (0.014 s); catalog validated 310 skills and isolated library mappings. Supplied excerpt omits revision stamp, individual tier/zoom captures and raw JUnit; no Vulkan execution reported.
