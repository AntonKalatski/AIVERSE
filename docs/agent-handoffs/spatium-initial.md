# SPATIUM — stage 1 CPU foundation and engine-wide migration
Date: 2026-12-07. Task: #341.
Branch: `feature/aiv341_spatium`. Base main: `27dae8195f409c3747f4b013b44a7ebf23071472`.
Implementation commit: `3467b1451d3052aea739a1a1e86aeb9603c98abe`.
Stage code/configuration/manifest tip before handoff: `81cf5f0f958d1dd879d91a578044eaa9e1279b20`.

## Delivered
- `libraries/include/aiverselib/algorithms/AdaptiveSpatial.h`: generic immutable-on-read CPU index facade over existing flat, SpatialHash and Bvh algorithms; explicit backend override; deterministic Auto policy; inclusive integer bounds; stable sorted unique IDs; point/AABB/CSR batch queries. Duplicate IDs and invalid bounds/configurations rejected before publication. No dependency added to engine.
- `tests/libraries/spatium.cpp`, `tests/libraries/CMakeLists.txt`: backend parity, boundary/extreme coordinates, whole-world query, empty snapshot, duplicate rejection and Auto policy fixture.
- `libraries/catalog.json`: spatial package 0.3.0 and public-header dependency.
- `skills/core/aiverse-spatial/SKILL.md`, `skills/world/aiverse-spatial-queries/SKILL.md`: initial public API and limitations.
- `docs/devlog/systems.json`, `docs/agents/feature-policy.json`, `docs/features/spatium-adaptive-queries.json`: roadmap, ownership and pending feature manifest.
- Existing APIs and serialized gameplay state are unchanged. The new index is transient, not an ECS authority. This is not a production replacement yet.

## Mandatory engine-wide migration (owner request)
Inventory all first-party spatial query call sites and group by semantics before editing. The following are starting points, not an exhaustive audit:
- ECS/game broad phase: `engine/game/MapGrid.h`, `engine/game/MapGrid.cpp`, `engine/game/GameState.h` and callers such as MechCrowd. Preserve sphere/planet topology and stable simulation ordering.
- Native world/collision: `engine/world/SpatialWorld.cpp`, `engine/world/TriangleCollision.cpp`, collision streaming and physics adapters. Preserve exact narrow-phase and ray hit/tie-break semantics.
- World processes: `libraries/include/aiverselib/world/EvolveSpatialIndex.h`, PHYSIS, NEREID and terrain consumers; preserve fixed-point, snapshot, rollback and dirty/version semantics.
- View/render: `engine/view/Frustum.h`, STRATA, visibility, camera and shadow caster queries. Multi-camera per-view state and conservative occlusion; no false negatives.
- Lighting/baking/VFX: `engine/render/GiGpuBvh.h`, `engine/render/LumaWeaveDdgiSpatialIndex.h`, `engine/bake/Bvh.h`, `engine/fx/SpectraFunctionalSpatialIndex.h`. Preserve optimized backend ownership, native ray traversal, GPU resource lifetime and feature-specific masks.
- AI, navigation, streaming, network interest, Studio picking: discover actual call sites and migrate only against their established behavior.

All first-party public spatial-query call sites must eventually route through the shared contract or an owner-reviewed typed backend adapter. Do not remove specialized ray-tracing BLAS/TLAS, physics narrow-phase, portal/navmesh topology, or GPU hierarchy merely to force a common storage layout. They become backends where applicable. Record genuine exclusions (third-party internals or algorithms not answering spatial queries) explicitly. No silent legacy fallback or competing state authority.

## Next stages / gate
1. Establish canonical engine-owned generic spatial primitives. AGENTS.md forbids engine dependencies on libraries: relocate reusable implementation and update existing users/catalog/export paths together; do not make a duplicate engine copy. Review affected owners and parallel work first.
2. Build incremental update/refit support, multi-resolution grids and BVH4/8; add float presentation bounds and deterministic fixed-point simulation contract separately. Extend query contract with sphere, nearest, segment/ray and frustum semantics, including filtering.
3. Build replayable CPU benchmarks against baseline and per-backend correctness fixtures. Auto selection currently uses count/locality and bounded replication; no measured superiority. Track build/update/query cost, memory, hit parity, p50/p95/p99.
4. Migrate one subsystem at a time: test old/new parity on identical snapshots, then switch its call sites and remove redundant index/query implementations where safe. Maintain a call-site migration ledger and add CI guard against new bypasses. Keep hardware acceleration as a backend.
5. GPU flat/compaction, wide BVH traversal, HZB and per-view temporal visibility; invalidate by movement, scene revision, occluder changes and camera cuts. Metal/Vulkan/GLES fallback parity and real GPU acceptance.
6. Complete skill/catalog/native consumer checks, applicable MCP/Studio diagnostics, feature evidence and exact merged-tree Mac quick gate before squash to main.

## Evidence and blockers
- Repository files read and committed through GitHub connector. JSON roadmap/manifest/catalog edits parsed during preparation.
- Native compilation, `spatium_cpu_parity`, library catalog check, library/native-consumer tests, layer check, skill catalog generation/check, feature checker, benchmark, Mac quick gate: **NOT RUN**.
- Build container had no checkout; remote git access failed DNS resolution. No test report fabricated. No GPU validation, no measured speedup, no completed consumer migration.
- First actionable verification: check out this branch, configure the existing tests/libraries CMake project in the approved build root, build target `aiverse_spatium_tests`, run `ctest -R '^spatium_cpu_parity$' --output-on-failure`; then run the catalog and native-consumer gates. Record committed-tree evidence.
- A mistakenly named empty branch `feature/aivundefined_spatium` was created during task-number extraction; it points to the base, has no stage edits, and is not the work branch. No branch deletion was performed.
