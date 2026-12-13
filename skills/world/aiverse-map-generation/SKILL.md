---
name: aiverse-map-generation
description: Use the AIVERSE deterministic map generator (presets, seeds, fair starts) from any project or native module.
---

# AIVERSE generation

Resolve paths relative to the engine root. Read `libraries/catalog.json`,
`docs/libraries.md` and `docs/native-modules.md` before integration.

## Select and integrate

- Layer: **simulation**. Current coverage: Existing deterministic map generator.
- Read `engine/game/gen/MapGen.h` as the current API authority. No Lua implementation is required.
- Reuse generation presets and engine seeds. Validate fair starts and connectivity. New Poisson/WFC adapters remain planned.
- Use the existing C++ engine API documented in the source above. This reference entry is not a standalone library target.
- Use `examples/native/libraries` as a compiling project-local example.
- Pin with `python3 tools/libraries/catalog.py pin generation --project /absolute/game` for C++ foundation entries; verify with the same command using `verify` before upgrading.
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

## GPU twins

`engine/game/gen/GpuGen.h`: `GpuGenNoise` (valueNoise2, gradNoise2, gradNoise3, fbm2, fbm3 for a batch of
points) and `GpuGenDistance` (capped 8-neighbour distance, `GenDistance.h`), bit-identical on Vulkan, GLES and
Metal. Limits and method: docs/compute-gpu.md "Map generation". Tests: `compute_gpu_vulkan` / `compute_gpu_gles` /
`compute_gpu_metal`. When you change GenNoise.cpp or GenDistance.h, change the kernel text in GpuGen.h in the same
commit and rerun those tests.

## Verify

Run `python3 tools/libraries/catalog.py check`, `python3 tests/libraries/run.py` and
`python3 tests/libraries/native_consumer.py` after integration changes.
For simulation integration run full engine tests and headless restore/template checks from AGENTS.md.
Coverage is deliberately bounded by the catalog; do not claim BT/GOAP, flow solvers or the entire
category is implemented when only its foundational API exists.

Runtime library: none. This recipe integrates an existing engine subsystem or runs host tools;
it does not provide a separate runtime implementation. Pin the engine revision for that owner.
