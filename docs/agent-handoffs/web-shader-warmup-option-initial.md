# Web shader warmup build option — issue #427

Owner: build (client loading). Branch `claude/project-thread-mm3bcr`.

## Change

- Build option `packaging.targets.web.shaderWarmup`: `all` (default, previous behaviour), `visible`, `after-first-frame`.
  `aiversebuild --shader-warmup <mode>` and MCP `build_start {shaderWarmup}` override it; `tools/aiversebuild/WebShaderWarmup.h`
  validates it and passes CMake `AIVERSE_WEB_SHADER_WARMUP` (`platform/cmake/WebShaderWarmup.cmake`, a compile definition of
  `apps/client/ClientLoading.cpp`). Client `--shader-warmup` (URL `?shader-warmup=`) overrides at run time.
- Applies only to sliced web loading (no KHR_parallel_shader_compile). `GameClient::queueLoadingWarm` keeps types in the chosen
  set on the loading screen; the rest go to `postLoadWarmTypes_`, which `GameClient::framePostLoadWarm` warms after the first
  map frame inside the existing one-link-per-frame loading budget (the unbudgeted pending-job poll is skipped meanwhile).
  `visible` = types with an object within `visibleRadius(cam_)`, all unit types and `loading.warmTypes`.
- Skill `aiverse-release-build` step 3d asks the question; `docs/startup-loading.md` "Web shader warmup".

## Tests

- `tests/build/web-shader-warmup/settings.cpp` (g++ -Wall -Wextra -Werror): PASS. CI: `web-shader-warmup-contract` workflow.
- Emscripten 6.0.13 Release web client, CI flags, `-DAIVERSE_WEB_SHADER_WARMUP=visible`: builds.
- `platform/web/smoke.mjs` with `AIVERSE_SMOKE_NO_PARALLEL_SHADER_COMPILE=1`, skirmish valley (5 types), headless Chromium/SwiftShader:
  all — assets ready 789 ms, first map frame 5.8 s; visible — 749 ms / 5.9 s (all 5 types are in the first view on this map);
  after-first-frame — 219 ms / 3.0 s, then "shader warmup after first frame done". All three passed with a normal frame.
- NOT RUN: real Android devices (Nord 2), MCP `build_start` call, native builds of Workspace.cpp (syntax unchanged pattern).
