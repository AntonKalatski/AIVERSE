# Windows build agent: VIVID MSVC C1001, 2026-12-05

Area: Windows build and tests of `main` (user-assigned Windows build agent). No capability area taken.

## Tested tree

- Source: `main` at `f71628def75bab505f20e65669ee311dba13ae93`, own detached worktree, build tree in `$BUILD_ROOT/win-main-f71628def/build`.
- Machine: Windows 11 Pro 10.0.26200; Visual Studio 17.14.33, but the build used MSVC toolset 14.38 (cl 19.38.33145);
  CMake 3.31.6; Python 3.12.10; Node v26.14.0. GPU: NVIDIA GeForce RTX 5080.
- Configure: `cmake -S <worktree> -B $BUILD_ROOT/win-main-f71628def/build -G "Visual Studio 17 2022" -A x64`
  (preset `windows-msvc`, explicit external `-B`).
- Build: `cmake --build <build> --config Release -- /m:4` — **exit 1** (1745 s).
- Tests: `ctest --test-dir <build> -C Release --output-on-failure -j 3` — **exit 8**.

## Real results (Release, `f71628def`)

```
94% tests passed, 42 tests failed out of 685
headless skirmish --seed 3: Result: winner=Blue  405 game-s  commands=204  Checksum: fe7dfb5e710a20ae
client AIVERSE_GFX=vulkan: exit 0, screenshot written (first map frame 11.6 s, reflection.water 5.6 s of it)
client AIVERSE_GFX=gl:     exit 0, screenshot written (first map frame 19.0 s, reflection.water 8.8 s of it)
Studio vulkan / gl: NOT RUN (AiverseStudio.exe not built: studio-web bundle missing, npm not reachable from cmd.exe)
Debug: NOT RUN
```

First build errors — all `fatal error C1001: Internal compiler error` (`msc1.cpp`, line 1587):

- `engine/character/vivid/HumanCreatorWorkbench.h(58,26)` in `aiverse_editor_core` and `aiverse_vivid_human_figure_tests`
- `tests/vivid/human_creator.cpp(34,25)` in `aiverse_vivid_human_creator_tests`
- `tools/vivid-creator/main.cpp(182,15)` in `aiverse_vivid_creator`

No other compile or link errors. The 42 test failures follow from them: 22+ tests are Not Run because their
executables were not built (`aiverse_tests`, `editor_scene_*`, `editor_shell_command`, `editor_agent_link`,
`editor_lua_inspector_sandbox`, `model_inspector`, `modeling_authoring`, `surface_proxy`, `vfx_graph_ops`,
`physis_authoring`, `physis_nature_preview`, `physis_field_authoring`, `terraweave_sparse_editor`,
`terraweave_editor`, `lens_ops`, `strata_editor`, `terraweave_caverns_editor_test`, `vivid_human_figure`,
`vivid_human_creator`, `world_operator_jobs`); the Python MCP tests fail on launching the missing editor server
(`scenario_timeline_mcp`, `time_series_mcp`, `selection_targeting_mcp`, `terraweave_meadow_mcp`,
`model_inspector_mcp`, `modeling_volume_csg`, `physis_mcp`, `locomotion_map_mcp`, `studio_animation_preview`,
`lens_mcp_stdio`, `ai_graph_mcp_stdio`, `native_simulation_checks_mcp`, `idle_numbers_mcp`, `order_upgrade_mcp`,
`simulation_budget_mcp`, `world_persistence_mcp_stdio`).

Evidence (logs with paths replaced, screenshots): branch `test/windows-f71628def` (commit `585373afd`), `docs/evidence/windows/f71628def/`.

## Fix on this branch

Commit `f5b829162a0b37c32eb281d42033cc9620b24fb4` (`fix/windows-vivid-msvc-ice`, based on `origin/main` `aec9f3862`).
All three crash sites default-construct `aiverse::vivid::HumanCreatorSession`, whose only constructor had the default
argument `HumanDNA dna=HumanDNA{}` (a large aggregate with nested default member initializers and `std::string`s).
The default argument is replaced by a separate default constructor defined in `HumanCreatorSession.cpp`
(delegates to the `HumanDNA` constructor, still validates). Shared code, no compiler or game conditionals.

Paths: `engine/character/vivid/HumanCreatorSession.h`, `engine/character/vivid/HumanCreatorSession.cpp`.
API: `HumanCreatorSession()` is now a non-explicit default constructor; `HumanCreatorSession(HumanDNA)` stays explicit.
Save format: unchanged.

## Verification of the fix

- MSVC 14.38 on Windows: **NOT RUN** — the fix is a hypothesis until the Windows tree is rebuilt.
- Linux, gcc 13.3.0, Ninja Release, focused tree on `f5b829162`: built `aiverse_vivid_human_creator_tests` and
  `aiverse_vivid_human_figure_tests` (0 warnings), `ctest -R "vivid_human_creator|vivid_human_figure"`:
  `100% tests passed, 0 tests failed out of 2`. This only shows no regression on gcc, not the MSVC fix.
- Mac quick gate: NOT RUN (integrator gate before `main`).

## Next step

1. Windows: rebuild the same tree on this branch — targets `aiverse_editor_core aiverse_vivid_human_creator_tests
   aiverse_vivid_human_figure_tests aiverse_vivid_creator aiverse_tests`, then full `ctest -C Release -j 3`.
2. If C1001 remains, check whether the VS 17.14 toolset 14.44 is installed (the machine compiled with 14.38) and
   reduce `HumanCreatorWorkbench`'s inline constructor / `HumanCreatorDocument` member initializers next.
3. Fix the run script's Studio web step (npm only as a PowerShell shim) and run Studio on vulkan and gl; then Debug.

## 2026-12-05, run 2: Windows Release of `a38e9d488` (this branch)

Same machine and toolset (MSVC 19.38.33145), same build tree reused (`-Reuse win-main-f71628def`),
`cmake --build --config Release -- /m:4`, then `ctest -C Release -j 3`. Evidence: branch `test/windows-a38e9d488`,
`docs/evidence/windows/a38e9d488/`.

```
build-Release exit=1 (291 s)   ctest exit=8: 99% tests passed, 8 tests failed out of 687
headless skirmish --seed 3: winner=Blue 405 game-s (checksum line in evidence)
client vulkan: exit 0, screenshot   client gl: exit 0, screenshot   Studio vulkan/gl: NOT RUN (web bundle)
```

- **C1001 is gone**: `aiverse_editor_core`, `aiverse_vivid_*` built; `vivid_human_figure` and `vivid_human_creator`
  **Passed** on MSVC, as did the editor / MCP tests that failed in run 1 (e.g. `lens_mcp_stdio`, `world_operator_jobs`,
  `terraweave_caverns_editor_test`).
- New first error, from `main` (stochastic tiling `57ca28e17`), not Windows-local:
  `engine/view/game/GameTerrainShaders.h(725,1): error C2026: string too big` in `aiverse_game_view`,
  `aiverse_stochastic_tile_tests`, `aiverse_stochastic_tile_glsl_test`, `aiverse_sun_shadow_slope_glsl_test`,
  `aiverse_lighting_lighting_terrain_gi_shader_contract_test`. The repository check agrees:
  `msvc_string_limits` fails (also on Linux: `python3 tools/msvc/check_string_limits.py .` on `origin/main`
  `8e86c1034` reports `GameTerrainShaders.h:429: string literal piece is 17208 bytes`).
- Failed: `macro_appearance_shaders` (0xc0000409, glslang `0:1724: 'V' : undeclared identifier ... missing #endif`),
  `aiverse_tests` (Not Run), `stochastic_tile` (Not Run), `msvc_string_limits`, `stochastic_tile_glsl` (Not Run),
  `strata_editor` (0xc0000409), `rt_deform_visibility_vulkan` (0xc0000409),
  `terraweave_mixed_luma_scene_vulkan` (`CHECK failed: (result.terrain==ClipmapAndFallback)==expectTerrain`).
  Because `aiverse_game_view` did not build, the tree mixed new libraries with test executables from run 1;
  these four failures are **not attributed yet** and must be re-checked on a fully built tree.

### Stage: split the oversized MSL literal

Commit `cb7460c4e` (cherry-pick of `55abe4955`): `engine/view/game/GameTerrainShaders.h`, the raw string piece from
line 429 is split with `)" R"(` before `#if TERRAIN_TIER >= 1` (convention of `ModelShaders.h`).
Checks actually run (Linux): `check_string_limits.py` → `0 oversized pieces`; the concatenated MSL text is
byte-identical to `origin/main` (script comparison); `g++ -std=c++20 -fsyntax-only` on the header passes.
MSVC build of it and Metal compile: NOT RUN.

### Next step

Windows: `-Ref origin/fix/windows-vivid-msvc-ice -Reuse win-main-f71628def` (full build must succeed), then full
`ctest -C Release -j 3`; triage `macro_appearance_shaders`, `strata_editor`, `rt_deform_visibility_vulkan`,
`terraweave_mixed_luma_scene_vulkan` on that tree. Studio web bundle: esbuild's install script runs `node` through
`cmd.exe`, where `node` is not on `PATH` on this machine; the run script now prepends the node directory.
