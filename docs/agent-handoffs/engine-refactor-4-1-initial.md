# engine-refactor-4-1 — stage handoff (items 1-9)

Owner: architecture
Branch: `claude/project-thread-ncmjjt` (from main f4b9c000)
Audit: 10 items, user chose all ("Давай все бери", 2026-12-12). Each item lands in main as its own squash.

## Commits

| Item | SHA | What |
|---|---|---|
| 1 | 65fa03be | Voxel sandbox game out of the engine: `engine/voxel` -> `games/voxel-sandbox/native` (+ tests, apps). `engine/game/HostSystems.h` gains `HostSystemsRegistrar`; the game registers `voxelGame` from an OBJECT library attached to `aiverse_game` (`target_sources(aiverse_game INTERFACE $<TARGET_OBJECTS:...>)`, so no static library drops the registration). `check_layers.py` knows the `games` layer. |
| 3 | e5b97698 | One CRC-32 / Adler-32 / PNG writer / base64 / SHA-256 in `engine/data` (`Checksums.h`, `PngWriter.h`, `Base64.h`, `Sha256.h`); CameraPng, BuildingPngEncoder, Spectra exports, RegionWalFrame, gRPC, WebSocket, glTF, meta/Encoding, pack/Sha256 call them. CTest `byte_codecs` (standard vectors + PNG goldens of the old encoders). kPi/lerp/V3 copies were left (render churn). |
| 2 | dea74426 | `engine/core/HashPrimitives.h`: FNV-1a 32/64, little-endian feeding, word-wise FNV mix, SplitMix64 finalizer/step; ~45 copies switched. LightmapData/LightmapUv keep their nonstandard basis; distinct algorithms (SpectraGraphRuntime, GpuMorphAssetCache, StrataCooked Hasher, View, GameView, EcsReactiveTargets, VoxelGen) untouched. |
| 4 | bba6f382 | `curveCatmullRomPoly2` / `curveCatmullRomHorner` in `engine/core/CurveKernels.h` replace Lanes (x2), Environment, GameWater, GameTerrainDetail, GamePlanetDetail. CTest `core_kernels` checks kernels and hashes against the replaced bodies bit for bit (Fixed and float). RoutesData (Gems weights) and CameraRailPath (centripetal) are single distinct forms. |
| 6 | 30e5726d | Engine folder tiers in `tools/layers/engine_tiers.json` (foundation < formats < device < simulation-core < simulation < presentation < host), checked by `check_layers.py`; inversions are debt T1/T2/T3 (ratchet; 72 after merging main, which added mods, neural, playtest, video, xr, collab, destruction). Doc: `docs/architecture-layers.md#tiers-inside-the-engine`. Tests in `tests/layers_subsystems_test.py`. |
| 9 | 0c0e7d58 | `engine/core/WorkerPool.h` (moved MotionWeaveWorkerPool): parallelFor, parallelForRanges, runOnThreads. PHYSIS ThreadPoolCellExecutor, cloth Batch, MotionWeave run on it; ModelGltf, PackWriter, AnimationJobScheduler use runOnThreads. Thread creation failure keeps started lanes (MotionWeave/cloth used to throw). |
| 8 | (stage 1) | `tools/flags/runtime_flags.py` + `tools/flags/runtime_flags.json` (355 flags after merging main) + generated `docs/runtime-flags.md`; CI job `layers` runs it. Dropping legacy A/B flags is per-flag and needs owners. |
| 7 | db691bf3 | GI paged-arena TLAS on `spatial::buildMedianSplitHierarchy` (StableSort). Other owners were already moved in main; `SunShadowStrataLeaves` (VSM) left for its owner. |
| 5 | (stage 1) | `engine/platform/KeyNames.h`: one key-name table for InputFlow assets, ClientGamepad keyName/keyFromName and DirectControls buttons (any key; Shift/Ctrl/Alt/Super short forms). Stage 2 (remove the legacy non-InputFlow fallbacks in `apps/client` when an action asset omits the Units.* contexts) changes behaviour for such projects and is not done. |

Item 10 (split Renderer3D): waiting for the user's timing decision (recommended: after the WebGPU and VSM threads land).

## Tests

Linux x86_64 GCC Release, branch tip 3b370484: full build clean; CTest 854/860. Failures outside this change: aiverse_net_tests (no IPv6), rt_deform_visibility_vulkan (lavapipe), release_tools (tree not configured with AIVERSE_PORTABLE_PATHS), compute_policy (caverns.mesh twin changed in main 4d2c34d1), compute_twin_catalog (ModelTextureBudget.h marker from main), sun_vsm_renderer_casters_vulkan (modelVertexOverrideGpuReady false on lavapipe; untouched code, not rerun on base). Focused passes: byte_codecs, core_kernels, voxel_game, voxel_bot_match, voxel_server, lighting_gi_gpu_paged_bvh, physis_parallel, motionweave_workers, tests/layers_subsystems_test.py. Summary: docs/evidence/engine-refactor-4-1-linux.log.txt. Not run: Mac, Windows, Android, iOS, HTML5.

## Risks

- Hash and curve moves are proven bit-exact by `core_kernels`; caches keyed by those hashes keep their names.
- WorkerPool: exceptions from cloth steps now reach the caller instead of terminating; results do not depend on lanes.
- Voxel: projects built with `AIVERSE_GAME_WITH_VOXEL_SYSTEMS=OFF` keep the old FATAL_ERROR checks.

## Next

Landed in main as one squash per item (user: land without cards). Rebuild and run CTest on main; Mac quick gate via the coordinator. Item 8 stage 2 (drop legacy A/B flags) and item 5 stage 2 (remove legacy non-InputFlow fallbacks in apps/client) need owner decisions; item 10 waits for the user's timing choice.
