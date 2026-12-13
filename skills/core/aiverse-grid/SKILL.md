---
name: aiverse-grid
description: Use AIVERSE C++ grid capabilities for four-neighbor multi-source distance fields, including native modules of external game projects.
---

# AIVERSE grid

Resolve paths relative to the engine root. Read `libraries/catalog.json`,
`docs/libraries.md` and `docs/native-modules.md` before integration.

## Select and integrate

- Layer: **simulation**. Current coverage: Four-neighbor multi-source distance fields.
- Read `libraries/include/aiverselib/Grid.h` as the current API authority. No Lua implementation is required.
- Use row-major IDs. False/nil cells are blocked. Bound work and cache under NativeState. Test borders and unreachable cells.
- Call `aiverse_native_module(...)` in the external game native/CMakeLists.txt, then `target_link_libraries(aiverse_native_<id> PRIVATE AIVERSE::libraries)`. Include `<aiverselib/Grid.h>`. The engine defines the target before loading game modules; do not add a second libraries subdirectory.
- Use `examples/native/libraries` as a compiling project-local example.
- Pin with `python3 tools/libraries/catalog.py pin grid --project /absolute/game` for C++ foundation entries; verify with the same command using `verify` before upgrading.
- Do not copy algorithms into the game. Extend the common library if a reusable operation is missing.

## Contracts

IDs and indices are zero-based unless documented otherwise; task worker IDs are positive.
Keep definitions immutable. Store persistent gameplay values in NativeState values/arrays,
reconstruct transient structures locally and write changes back before returning from a tick.
Library containers do not register ECS pools, hash themselves or serialize automatically.
Never retain references across rollback. Validate commands before calling helpers.
No floating-point scores or platform RNG in simulation. Supply sim.rng() through an explicit adapter
with the documented integer range. Resolve ties deterministically; sort entity inputs by index.
Presentation.h is presentation only and must not drive simulation outcomes.

## Verify

Run `python3 tools/libraries/catalog.py check`, `python3 tests/libraries/run.py` and
`python3 tests/libraries/native_consumer.py` after integration changes.
For simulation integration run full engine tests and headless restore/template checks from AGENTS.md.
Coverage is deliberately bounded by the catalog; do not claim BT/GOAP, flow solvers or the entire
category is implemented when only its foundational API exists.

Build selection: `AIVERSE::lib_grid`; native OBJECT modules call
`aiverse_native_use_libraries(target grid)`. Only this header library and its
declared dependencies are selected. See `skills/catalog.json` for dependency and responsibility routing.

Grid.h now provides gridFloodFill, gridComponents (minimum row-major ID labels), gridMorphology (dilate/erode, outside treated as zero), gridBoundary. Four/eight connectivity, bounded dimensions and iterations. No build/tests yet.

GridFields.h adds exact integer squared Euclidean distance, signed squared distance (not linear SDF; infinity sentinel for absent class), and bounded max propagation with attenuation. No build/tests yet.

GridVolume.h: 6/18/26 connectivity, volumeDistance (hop distance), volumeFloodFill, volumeComponents, cap 1048576 voxels. GridWatershed.h: seeded priority flood with fixed seeds and deterministic lexicographic relaxation; not physical hydrology. No tests yet.

GPU twin (package 0.4.0): `<aiverselib/algorithms/GpuGridFields.h>` (`GpuGridFields`, needs the repository root on the include path and a `gfx::Device`). `squaredDistance` / `signedSquaredDistance` run the same separable lower envelope per row and per column; `propagate` runs the same Jacobi passes; `volumeBegin` + `volumeStep` relax BFS distances or component labels until a pass reports no change in its `flags` slot (use it for `volumeDistance`, `volumeFloodFill` via `gpuVolumeFloodCells`, `volumeComponents`, and `gridComponents` as a volume of depth 1). Results are bit-identical to the CPU functions. `gridWatershed` has no GPU twin: its key is not monotone under extension, so only the CPU priority order defines the result. Tests `compute_gpu_vulkan`, `compute_gpu_gles`, `compute_gpu_metal`; see docs/compute-gpu.md.
