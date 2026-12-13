# Handoff — NAV library (path search out of SPATIUM)

Owner decision (2026-12-10): SPATIUM holds spatial structures and queries only. Pathfinding and navigation are a
separate library without a brand: NAV, `engine/nav`, namespace `aiverse::nav`, built on SPATIUM.

## What moved
- From `engine/spatial` to `engine/nav` (namespace `aiverse::nav`; `spatial::navmesh` became `nav`):
  `BestFirstSearch.h`, `GraphSearch.h`, `GraphHierarchy.h`, `GraphRegionCache.h`, `NavMesh.h`, `GridPathfinding.h`,
  `GpuGridNavigation.h`, `GpuGraphSearch.h`. The stage-45 `engine/nav` forwarders are gone.
- The paused SPATIUM stage-46 branch landed here: `Orca.h` (moved from `engine/game/Avoidance.cpp`),
  `GridLineOfSight.h` (string pulling moved from `MapGrid.cpp` / `MapGridSphere.cpp`), `GridJumpPoint.h` (JPS),
  `GridAnyAngle.h` (Theta*), `BidirectionalSearch.h`, `IncrementalPath.h` (LPA*, D* Lite), GPU twins
  `GpuGridPathQueries.h` and `GpuOrca.h`. `GpuFixedPoint.h` stays in `engine/spatial` (shared kernel helpers).
- `NavMesh.h`: the funnel core is a free function `funnelCorners(gates, corners)`; `Mesh::funnel` calls it.
  New GPU twin `GpuNavFunnel.h`.
- Callers switched: core/Graphs.h, mechanics/Traffic.h, bots/voxelnav, game MapGrid/MapGridSphere/MapHpa/
  MapHpaSphere/FlowField/ScriptGrid/ComputerPlayerTerrain/Avoidance, gen/GenTerrain, gen/GenWorld, libraries
  VolumeNav/TacticsGrid/TacticsLevels.

## Tests (renamed)
- `aiverse_nav_search_tests` (was spatium_paths46, plus grid fields from spatium_queries45),
  `aiverse_nav_path_migration_tests` (was spatium_path_migration45), `aiverse_tests nav_path_search_migration_golden`.
- GPU: `aiverse_nav_gpu_vulkan`, `aiverse_nav_gpu_gles`, `aiverse_nav_gpu_metal` (fixtures `tests/render/nav_gpu_*`).
  Navigation fixtures were removed from the SPATIUM GPU runners.

## Evidence (Linux x64, GCC Release, this container)
- nav_path_migration: "all path searches equal the pre-migration code"; golden test 5 checks, 0 failed (after the
  funnel refactor, hashes unchanged).
- NAV GPU on lavapipe (Vulkan) and llvmpipe (GLES): all PASS, bit-identical — flow field/HPA* tables; graph search
  67328 nodes; Theta*/JPS/bidirectional/string pulls 96 each, 61998 expansions; LPA*/D* Lite 32 planners,
  17408 pops; ORCA 2616 agents (304 to lp3); funnel 512 corridors, 6685 corners.
- Full build 378/378. CTest 799: failures `aiverse_net_tests` (known, no IPv6 in container) and
  `rt_deform_visibility_vulkan` (lavapipe dispatch check in RT deform test, outside this change).
- `tools/layers/check_layers.py` OK; skills catalog check OK; site check OK.

## Not run
- Metal (`aiverse_nav_gpu_metal`) and the Mac quick gate; Android. The user asked to merge first and test on main.

## Next
- Mac/Android NAV GPU twins via the Mac thread. SPATIUM stage 47: R-tree, multi-level hash grid, CCD.
