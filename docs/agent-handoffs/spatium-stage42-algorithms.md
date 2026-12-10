# SPATIUM stage 42 — new algorithms and migration of private spatial copies

Branch `spatium-stage42` (based on stage 41 `f1ec8abe79`). SPATIUM owns all spatial hashing, partitioning,
broad phase, neighbour search and culling; other subsystems are adapters.

## Commits

| SHA | Content |
|---|---|
| `fdf0c0fc33` | 42a: `GpuRayQuery.h` batched closest-hit rays over the wide BVH forest; `GpuNeighborGrid.h` hashed unbounded mode and k-nearest |
| `99e02246b7` | 42b: `CpuOcclusionRaster.h`, `SweptBroadphase.h`, `PairEvents.h`, `Bvh::rebuildDegradedSubtrees`, `BvhBuildPolicy::Ploc`, `SpaceFillingCurve.h`, `PortalVisibility.h`, `ShadowCasterCulling.h`, `InterestManagement.h` |
| `5f33c5d284` | 42c: CTest registration of the CPU tests |
| `22c401f4d5` | 42d: CityNet broadcast → `SortedCellGrid`; ReplicaServer → `SparseCellBuckets` |
| `2eb5f919c8` | 42e: TerraWeave fallen navigation, forest canopy, shore recovery → `SortedCellGrid` |
| `408b2f221c` | 42f: SpectraFX functional scheduler → `CenterCellClusters` |
| `f183353a91` | 42g: VIVID garment point grid → `CenterCellClusters` |
| `0c1d21d6d2` | 42h: game Avoidance / MechCrowd → `DenseCellLists` |
| `df7af3e7ee` | 42i: VIVID groom collision → `SortedCellEntries` |
| `6335ccbe3c` | 42j: NEREID ripple index → `KeyedIntervalIndex` adapter |
| `35c22d2f5d` | 42k: light-baker BVH → `spatial::TriangleBvh` (header-only), VIVID garment visibility BVH uses it |
| `6c9b689c62` | 42l: STRATA builder Morton keys → `mortonKey3` (bit-identical) |
| `742cc3f3ac` | 42m: skill and feature manifest |
| `5f65e403a8` | 42n: site devlog entry, roadmap, public-doc internal links removed (`build.py check` 0 errors) |
| `13f87b1b0e` | 42o: portable test oracles (no `__int128` under `-Wpedantic`) |

## Not migrated (by decision)

- `engine/systems/voxel/VoxelQuery.h` Fixed DDA: authoritative block picking; exact rational DDA would change
  rare boundary picks in recorded replays.
- `engine/render/StaticLightGrid.h`: baked light bins in float precision feeding a GPU layout/cache.
- GPU triangle BVHs with their own node ABI (`GiGpuBvh.h`, `GiGpuChunkBvhCache.h`, `MacroSurfaceRayVirtualBvh.h`,
  `LumaWeaveSdfBvh.h`/Hybrid), `SculptPickBvh.h` (refit), `MeshDistanceQueries.h` (double closest point),
  `StrataSourceSeams.cpp`, `GpuSceneCulling.h`: next stage (needs refit/double/GPU-ABI support in SPATIUM).
- Subgroup traversal: the RHI has no subgroup capability yet (gfx owner).
- GPU PLOC: CPU policy only; GPU port pending.
- Hierarchical hash grid already existed (`HierarchicalSpatial.h`).

## Evidence

Standalone (GCC 13 `-O2 -Wall -Wextra -Werror`, all PASS): `spatium_cpu_occlusion`, `spatium_swept_events`,
`spatium_treelet` (incl. PLOC), `spatium_curves` (incl. `mortonKey3` vs `mortonKey<3>` 200k), `spatium_shadow_casters`,
`spatium_portals`, `spatium_interest`, `spatium_migrations` (also Clang 18), `nereid_ripple_index` (identical
5538 queries / 32812 inspected before and after).

Full build, CTest and GPU fixtures: see "Integration run" below.

## Integration run

Tree `13f87b1b0e` (stage 42 merged with stage 41 handoff), Linux x64 container, GCC, `-Werror -Wpedantic`:
- Full build (ninja): OK. The first attempt failed only on `__int128` in two new test oracles; fixed in 42o.
- Full CTest `-LE '^(GPU|METAL|Metal|MetalGPU)$'` under xvfb: 773/774 passed; only `aiverse_net_tests` failed
  (no IPv6 in the container; same on main). Includes `spatium_migrations`, all new `spatium_*`,
  `vivid_metahuman_adapter`, `vivid_human_appearance`, `bake_tests`, `terraweave_review_fixes`,
  `spectrafx_functional_volume`, `nereid_ripple_index`, `aiverse_replica_tests`.
- `aiverse_spatium_gpu_vulkan` (lavapipe) and `aiverse_spatium_gpu_gles` (llvmpipe, `LIBGL_ALWAYS_SOFTWARE=1`):
  PASS, including neighbour grid (clamped, hashed, k-nearest), HZB both conventions and GPU rays 3000/3000 bit-exact.
- Not run: Metal (no Mac), Mac quick gate.

## Next

GI/LumaWeave GPU BVH consolidation, `SculptPickBvh` refit and `MeshDistanceQueries` on a shared SPATIUM triangle
BVH, GPU PLOC, Metal verification of stage 41/42 GPU paths (Mac gate).
