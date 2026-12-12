# SHATTER D2-D3 — destruction assets, area damage, load paths (2026-12-13)

Branch `claude/project-thread-d75g8s`, code commit `1a8aeb33`.

## D2 — assets
- `engine/destruction/Asset.h`: format `aiverse.destruction` v1 (chunks parents-first with id, node, parent,
  anchored, health, armor, mass, box; bonds a/b/strength). `parseAsset` (strict, output untouched on failure),
  `assetJson`, `instantiate(world, asset, offset, debris, &chunks)` all-or-nothing within budgets. Boxes read with the
  deterministic decimal parser in the deterministic mode.
- `libraries/modeling/Destruction.cpp` `destructionAsset(fractured, node, options)`: intact root + piece children,
  health/mass from volume, strength from shared area, bottom pieces anchored; validated by the engine parser.
- Op `destruction_bake` (ModelingOps, so MCP/CLI/Studio share it): fracture + revision + `models/<name>.destruction.json`.

## D3 — damage and load
- `engine/destruction/Load.h`: Q8 integer area damage kernel and BFS load paths (CPU references).
- `Destruction.h`: `AreaDamageRequest`/`applyAreaDamage` (keys shared with direct damage), stage `destruction.load`
  (runs when the structure changed; severs the carrier bond of every chunk whose load exceeds strength - damage),
  `Chunk.mass`, `Settings.loadPaths/loadPending`.
- GPU twins `engine/destruction/GpuDestructionLoad.h` (one body for Metal/Vulkan/GLES), catalog rows
  `destruction.area_damage`, `destruction.load_paths` (BitExact); fixture `tests/render/compute_gpu_destruction_fixture.h`.

## Tests (real, commit 1a8aeb33, Linux x64 gcc, deterministic build)
- `docs/evidence/shatter-destruction-d3-tests-2026-12-13.json`: destruction_core, destruction_load, FRACTURE, PHYSIS
  outbox, modeling physics (83 checks), destruction_bake, twin catalog, layers, numeric guard — all PASS.
- `docs/evidence/shatter-destruction-d3-gpu-vulkan-2026-12-13.json` (lavapipe) and
  `docs/evidence/shatter-destruction-d3-gpu-gles-2026-12-13.json` (llvmpipe, `EGL_PLATFORM=surfaceless`): all compute
  twins incl. SHATTER PASS.
- NOT RUN: Metal, float build, Windows, Mac quick gate, full aiverse_tests.

## Next
D4 debris: islands of detached chunks as bodies; Box3D in float mode through a bridge, `Real` integrator + twin in the
deterministic mode; sleep, rubble, lifetime, budget.
