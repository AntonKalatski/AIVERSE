# Museum demo (walkable) — handoff 2026-11-29

Branch `feature/material-showcase-20261129`, worktree `.worktrees/material-showcase`, base origin/main 60144e734.

## Changes
- `apps/renderbench/WalkHost.h` (new), `Bench.h`, `main.cpp`: `--walk` first-person mode (engine `physics::stepCharacter` + `render::CameraLook`, high-DPI window, optional autopilot via `AIVERSE_WALK_AUTOPILOT=1` and `walk.autopilot.waypoints`, report `walk`), recipe `"geometryScene"` (GeometryScene load/draw/collect/shutdown).
- `apps/renderbench/SceneAssets.h`: per-model `"scale"`.
- `CMakeLists.txt`: renderbench links `AIVERSE::physics` and defines `AIVERSE_BENCH_WALK` when `aiverse_physics` exists (`-DAIVERSE_ENABLE_PHYSICS=ON`).
- `tools/renderbench/museum_showcase.py` (new generator), `demos/museum/` (README, run.command, .gitignore), evidence `docs/evidence/museum-20261129/`.

## Evidence (real runs, Metal, Apple M3 Ultra)
- Build: `cmake -S <worktree> -B $BUILD_VOLUME/AIVERSE-builds/material-showcase/renderbench-release -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_ARCHITECTURES=arm64 -DAIVERSE_BUILD_RENDERBENCH=ON -DAIVERSE_ENABLE_PHYSICS=ON`; targets `aiverse_renderbench aiverse_terraweave_vegetation`.
- Stills: 8 cameras `complete: true` at `--profile full`.
- STRATA: first load without cook 404 s for 1.4 M triangles; cooked via `AIVERSE_STRATA_COOK_OUT`, later loads 0.37–0.40 s.
- Temporal noise (frozen camera, 16 frames, 960×540): hall 1 0.61, atrium 1.52 mean RGB8.
- Walk autopilot: feet (-13.96, 2.245, 0.28), grounded, 22/23 waypoints, collision 6646 triangles.

## Findings
- Luma (`quality high`) caps its light buffer at 32768 px (ultra 65536): 1/8 of 1080p, 1/16 of 4K — blocky shadows and shimmer in motion. Museum uses the static light grid with baked cube shadows instead. Worth a LUMA note/hero-quality tier.
- Dynamic GI GPU backend: "dynamicGI source publication failed" without diagnostic (see material-showcase handoff); CPU used.
- `AIVERSE_ENABLE_PHYSICS` defaults OFF, so `--walk` needs it explicitly.
- GeometryScene JSON is strict: `version: 1`, unique `id`, boolean `strata`.

## Not run
Merged-tree Mac quick gate (`run-tests.sh --quick`), other backends, interactive human walk test (computer use cannot drive the bare executable window; autopilot used instead).
