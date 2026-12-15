# liqua-fluids — F0/F1 handoff

Owner: physics/liqua (thread "Объёмные жидкости")
Branch: claude/project-thread-tf8bqe
Roadmap: physics/liqua-volumetric-liquids in-progress, target 4.2.0 (landed in main e4aee726).

## F1: CPU reference solver (stage commit 68ed51c2)
- `engine/fluid/Liqua.h`: `BasicLiquaSolver<S>` (Fixed or FloatReal), `LiquaSolver = BasicLiquaSolver<Real>`;
  Position Based Fluids in kernel units, neighbour lists from SPATIUM `gpuNeighborReference`.
- `engine/fluid/CMakeLists.txt`: INTERFACE target `aiverse_fluid`, CTest `liqua_cpu`.
- `docs/agents/liqua.md` area rules, routed from AGENTS.md.

Tests: `ninja aiverse_liqua_tests && ctest -R liqua_cpu` on Linux x86_64 GCC, Release: passed (2.2 s). Output
(fixed): rest n=288 maxSpeed 1.58 maxDensity 1.015; dam n=320 meanY 2.50->0.44 maxX 1.75->7.75. Float numbers
within 1% of fixed. Mac/Android NOT RUN.

Next: F2 GPU twin `engine/fluid/GpuLiqua.h` (one shader body, shared real scalar helper), catalog row,
compute runner parity.

## F2: GPU twin (stage commit 7bf0032d)
- `engine/fluid/GpuLiqua.h` (`GpuLiquaSolver`), `engine/compute/GpuReal.h` (mode-generic shader scalar, support
  header), catalog row `fluid.liqua_substep`, fixture `tests/render/compute_gpu_liqua_fixture.h`, docs/compute-gpu.md.
- Tests (Linux x86_64, GCC, Release, this branch at 7bf0032d):
  - `aiverse_compute_gpu_vulkan` on lavapipe: COMPUTE GPU twins PASS; liqua fixed 504 particles x 40 substeps
    bit-identical; float one substep max error x 8.2e-7, v 9.5e-5.
  - `aiverse_compute_gpu_gles` on Mesa llvmpipe (EGL surfaceless): same numbers, PASS.
  - `aiverse_liqua_tests` (CTest liqua_cpu): PASS. `check_twin_catalog.py`: OK (84 rows). `check_numeric_mode.py`: ok.
  - Metal (`compute_gpu_metal`), Android: NOT RUN (requested from the Mac thread through the coordinator).
- Next: F3 colliders (container walls with boundary density, static SDF, kinematic shapes, Box3D coupling, buoyancy).

## F3: walls, SDF geometry, bodies (stage commit fc9554b9)
- engine/fluid/Liqua.h (boundary table, BasicLiquaSdf, BasicLiquaBody, body impulses), engine/fluid/GpuLiqua.h
  (boundary/SDF/body passes, clear + body reduction kernels), engine/compute/GpuReal.h (rAbs), tests updated.
- Tests (Linux x86_64 GCC Release): liqua_cpu PASS (rest, dam, jet, cup, floating/sinking box, both scalars);
  compute_gpu_vulkan (lavapipe) and compute_gpu_gles (llvmpipe): liqua fixed bit-identical incl. 908 body contacts,
  float max error 5.8e-7 / 7.3e-5; COMPUTE GPU twins PASS. Metal / Android NOT RUN.
- Next: F4 materials (viscosity per material, cohesion, lava temperature and solidifying, mud), emitters, drains.

## F4: materials, emitters, drains (stage commit 27456cf0)
- engine/fluid/Liqua.h (materials, presets, temperature, frozen, wall drag, emitter, drain), engine/fluid/GpuLiqua.h
  (state buffer, heat + material passes), fixture and CPU tests.
- Tests (Linux x86_64 GCC Release): liqua_cpu PASS; compute_gpu_vulkan (lavapipe) and compute_gpu_gles (llvmpipe):
  COMPUTE GPU twins PASS, liqua fixed 564 particles x 40 substeps bit-identical (positions, velocities,
  temperatures, body impulses; 36 frozen lava); float max error x 7.9e-7, v 9.1e-5, T 6.8e-5. Metal / Android NOT RUN.
- Next: F5 ECS host (components FluidVolume/Emitter/Drain/Body, systems, persistence, Box3D bridge, headless).

## F5: ECS, persistence, Box3D bridge (stage commit b596939a)
- engine/fluid/LiquaEcs.h, LiquaInstall.h, LiquaBox3D.h; tests/fluid/liqua_ecs_test.cpp, liqua_box3d_test.cpp; CMake.
- Tests (Linux x86_64 GCC Release, build with AIVERSE_ENABLE_PHYSICS=ON): ctest -R liqua -> liqua_cpu, liqua_ecs,
  liqua_box3d 3/3 passed. Save 21.8 KB mid-run, 20 ticks identical checksums after load. Float-mode syntax check of
  LiquaEcs.h passed. Metal / Android NOT RUN.
- Next: F6 rendering (screen-space liquid surface, spray via SpectraFX, NEREID hand-over), then F7 Studio/MCP/skill.

## F6: surface rendering, NEREID hand-over (stage commit cad7ff68)
- engine/fluid/LiquaRender.{h,cpp}, LiquaShaders.h (target aiverse_fluid_render), LiquaNereid.h, Liqua.h drainIf;
  tests/fluid/liqua_render_fixture.h + liqua_render_vulkan.cpp / liqua_render_gles.cpp / liqua_render_metal.mm,
  liqua_nereid_test.cpp; frames docs/evidence/liqua-f6-vulkan-{water,mud,lava}.png, liqua-f6-gles-lava.png.
- Tests (Linux x86_64 GCC Release): liqua_render_vulkan (lavapipe) PASS and liqua_render_gles (llvmpipe,
  EGL_PLATFORM=surfaceless) PASS: 4500 particles per case, coverage water 0.121 / mud 0.158 / lava 0.161, speckle
  <= 0.012, water mean rgb 54 84 117, mud 102 72 48, lava 13.3k glowing px; Vulkan vs GLES mean abs difference
  0.0006/255. liqua_nereid PASS (248 of 384 handed over in 60 ticks, 31.0 L, 20 ticks identical after load).
  liqua_cpu and liqua_ecs re-run PASS. check_twin_catalog OK, check_numeric_mode ok, check_contracts 0 errors,
  float-mode syntax check of LiquaNereid.h + LiquaRender.h passed. liqua_render_metal / Android NOT RUN.
- Not done in F6: spray/foam emission into SpectraFX, occlusion by scene depth, Renderer3D hook (moved to F7).
- Next: F7 Studio panel, MCP ops, skill aiverse-liqua, examples (vessel, fountain, lava, mud), web demo.

## F7a: scene data, GameCore, MCP, Studio panel, skill (stage commit 7b4aaee5)
- engine/fluid/LiquaData.h, engine/game/GameCore.{h,cpp} (setupLiquids), apps/editor/core/LiquaOps.cpp (+ Workspace
  registration, CMake), apps/studio-native/StudioTools.h, apps/studio-web/src (nestedDock, toolPanels, windowGroups,
  workspaces, StudioPanelRenderer), skills/world/aiverse-liqua/SKILL.md, tools/skills/catalog.py + skills/catalog.json,
  docs/liqua.md, tools/mcp/audit_registry.py; LiquaRender composite depth; tests liqua_data_test.cpp,
  liqua_gamecore_test.cpp, tests/liqua_mcp.py, render fixture occlusion case.
- Tests (Linux x86_64 GCC Release): liqua_data PASS; liqua_gamecore PASS (mushrooms template, 672 -> 737 particles,
  20 ticks identical after load); liqua_mcp PASS against built aiversemcp (preview hash equal after save/reload);
  liqua_render_vulkan + liqua_render_gles PASS incl. occlusion (0 px leaked); audit_registry.py PASS
  (tools/list == mcp_registry); skills audit --strict 0 errors; catalog check OK; studio-web typecheck OK,
  test:dock 80/80, test:shell 68/68; tools/studio/test_scene_tools.py has 1 failure that also fails without these
  changes (capture lifecycle string). Native Studio visual check NOT RUN (no Mac/desktop here). Metal NOT RUN.
- Next: F7b examples (vessel, fountain, lava, mud) as demo project + web build, Studio frames; then F8.

## F7b: game view, demo project (stage commit 71a11bec)
- engine/view/game/GameLiquids.{h,cpp} + GameView.{h,cpp} (GameScene::liquids, layer "liquids", liquids_ owner),
  CMakeLists.txt (aiverse_game_view links aiverse_fluid_render), engine/fluid/LiquaEcs.h (LiquaLook),
  LiquaInstall.h (liqua.look v1), LiquaData.h (liquaSpawn writes the look; liquaRealJson template),
  LiquaRender.{h,cpp} + LiquaShaders.h (depth reference ref.x, two smoothing rounds), engine/fluid/CMakeLists.txt
  (Fixed.cpp moved from aiverse_fluid_render to the render test executables; new liqua_game_view test),
  engine/game/GameCore.cpp (dt/substeps follow the tick rate), engine/core/Fixed.cpp (fast exact isqrt64),
  demos/liqua-pools, docs/liqua.md, docs/agents/liqua.md, tests/fluid/liqua_game_view_test.cpp,
  liqua_gamecore_test.cpp; frame docs/evidence/liqua-f7b-game-vulkan.png.
- Tests (Linux x86_64 GCC Release): liqua_game_view PASS (1968 particles, water 672 / lava 576 / mud 720, radius
  0.045, half-tick shift 0.0205 m); liqua_gamecore PASS (672 -> 867 particles, 6 substeps of 1/120 s, look recorded,
  20 ticks identical after load); liqua_cpu, liqua_ecs, liqua_nereid, liqua_data, liqua_mcp PASS; full
  aiverse_compute_gpu_vulkan (lavapipe) and aiverse_compute_gpu_gles (llvmpipe) suites rc=0, liqua fixed 40 substeps
  bit-identical; liqua_render_vulkan + liqua_render_gles PASS (mud speckle 0.000 after the depth reference).
  isqrt64 new == old on 25M inputs. AiverseGame on demos/liqua-pools under Xvfb, Vulkan lavapipe: liquids drawn,
  frame captured at 14 s game time. check_twin_catalog OK, check_numeric_mode ok, check_contracts 0 errors,
  float-mode syntax check of GameLiquids.cpp OK (GameCore.cpp float-mode errors are pre-existing in other headers).
  Metal / Android / web NOT RUN (no Emscripten here).
- Perf measured (bench over the demo map, 6 substeps): deterministic ~150 ms per 5000 particles per tick after the
  sqrt fix (was ~460 ms with the build running), float ~70 ms. The CPU path in games is limited to a few thousand
  particles; F8 must step volumes on the GPU twin in the game.
- Next: F8 (GPU-resident stepping in game hosts, incremental upload, terrain boundary), web build of the demo via
  coordinator, then squash into main with devlog entry.

## F8a: GPU stepping of live volumes in games (stage commit cbee2007)
- engine/fluid/LiquaGpuStep.h (new), Liqua.h (adoptSubstep), LiquaEcs.h (LiquaSubstep hook), LiquaInstall.h
  (install provider), engine/game/GameCore.{h,cpp} + Avoidance.cpp (policy-driven runner, setLiquaCompute),
  tests/render/compute_gpu_liqua_fixture.h (runStepper), docs/compute-gpu.md, docs/liqua.md, docs/agents/liqua.md.
- Tests (Linux x86_64 GCC Release): aiverse_compute_gpu_vulkan (lavapipe) and aiverse_compute_gpu_gles (llvmpipe)
  full suites rc=0; LIQUA: fixed 40 substeps bit-identical, live stepper 48 substeps 367..564 particles (emitted 115,
  drained 312) hash and body impulses bit-identical, float within tolerance. liqua_cpu, liqua_ecs, liqua_gamecore
  PASS. AiverseGame demos/liqua-pools with AIVERSE_COMPUTE=gpu: gdb shows LiquaGpuStepper::substep called from
  liqua.step; frame rendered. check_twin_catalog OK, check_numeric_mode ok, check_contracts 0 errors, float-mode
  syntax check of LiquaGpuStep.h OK. Metal / Android NOT RUN; real-GPU speed not measured here (lavapipe is a CPU).
- Next: squash F1-F8a into main (devlog entry with frames, roadmap item stays in-progress or done per scope),
  later: batch substeps per GPU frame, GPU-resident render upload, terrain boundary.

## F9: terrain boundary, glass walls, half resolution, batched GPU substeps (branch claude/project-thread-tf8bqe)
- Paths: engine/fluid/{LiquaData.h, LiquaEcs.h, LiquaInstall.h, LiquaGpuStep.h, LiquaRender.{h,cpp}, LiquaShaders.h},
  engine/game/GameCore.cpp, engine/view/game/{GameLiquids.{h,cpp}, GameView.cpp}, apps/editor/core/LiquaOps.cpp,
  demos/liqua-pools (walls on map 1, new map 2 slope, rules terrain heightfield), tests/fluid/liqua_data_test.cpp,
  tests/render/compute_gpu_liqua_fixture.h, docs/liqua.md, docs/agents/liqua.md, skills/world/aiverse-liqua/SKILL.md,
  docs/devlog/systems.json (item liqua-ground-walls-batching in-progress), evidence docs/evidence/liqua-f9-*.png.
- Tests (Linux x86_64 GCC Release): liqua ctests 9/9 PASS; aiverse_compute_gpu_vulkan (lavapipe) and
  aiverse_compute_gpu_gles (llvmpipe) PASS incl. the batched case (bit-identical). Game frames captured on Vulkan.
  Metal, Android, web NOT RUN (half-resolution MSL edited without a Mac run).
- Behaviour change: drains act once per tick (after all substeps) instead of after each substep.
- Next: Mac quick gate + liqua_render_metal / compute_gpu_metal on the merged tree, rebuild the web demo, squash into
  main once the 4.1.0 freeze ends, flip the roadmap item, devlog entry with the three frames.

## F11: open bounds (branch claude/project-thread-tf8bqe)
- Paths: engine/fluid/{Liqua.h, GpuLiqua.h, LiquaGpuStep.h, LiquaEcs.h, LiquaInstall.h, LiquaData.h},
  engine/game/GameCore.cpp, engine/view/game/GameLiquids.cpp, apps/editor/core/LiquaOps.cpp,
  apps/studio-web/src/panels/toolPanels.ts, demos/liqua-pools (map 3 open slope), tests/fluid/{liqua_test,
  liqua_data_test}.cpp, tests/render/compute_gpu_liqua_fixture.h, tests/liqua_mcp.py, docs/liqua.md,
  docs/agents/liqua.md, skills/world/aiverse-liqua/SKILL.md, docs/devlog/systems.json (liqua-open-bounds).
- Design: SPATIUM hashed neighbour mode reused unchanged; removal limit; liqua.volume v2 with v1 migration.
- Tests and evidence: see docs/agents/liqua.md F11 and the landing commit message (only runs actually made).
- Next: camera particle zone + NEREID heightfield beyond.

## F12: particle zone near the camera (branch claude/project-thread-tf8bqe)
- Paths: engine/fluid/{Liqua.h, GpuLiqua.h, LiquaZone.h, LiquaEcs.h, LiquaInstall.h, LiquaData.h, LiquaNereid.h,
  LiquaRender.{h,cpp}, LiquaShaders.h}, engine/game/GameCore.cpp, engine/view/game/{GameLiquids.{h,cpp}, GameView.{h,cpp},
  GameTerrain.cpp}, apps/editor/core/LiquaOps.cpp, demos/liqua-pools/maps/lake.json, tests (liqua_data, compute_gpu zone,
  liqua_mcp), docs, skill, roadmap liqua-camera-zone.
- Tests: Linux ctest liqua|compute_gpu 11/11 (Vulkan lavapipe, GLES llvmpipe). Metal NOT RUN (fade circles in MSL
  composite, zone constants/clamp in the twin).
- Next: Mac liqua_render_metal + compute_gpu_metal; flow of the NEREID body into the zone; 5.0 items (FLIP, shallow
  water, mesh surface, LBM).
