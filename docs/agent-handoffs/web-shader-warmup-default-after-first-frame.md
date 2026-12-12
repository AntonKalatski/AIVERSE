# Web shader warmup default: after-first-frame (4.1.0)

Owner: build (client loading). Branch `claude/project-thread-6b4iaz`. Roadmap `build/web-shader-warmup-default-after-first-frame`
(target 4.1.0; 4.0.0 is not affected). Follow-up of #427 and `web-shader-warmup-option-initial.md`: the user chose to revisit the
default after the 3.3.0/4.0.0 RC; on 2026-12-12 it was approved for 4.1.0.

## Change

- Default `packaging.targets.web.shaderWarmup` is now `after-first-frame`: `tools/aiversebuild/WebShaderWarmup.h`
  (`kWebShaderWarmupDefault`), CMake cache default in `platform/cmake/WebShaderWarmup.cmake`, fallback define in
  `apps/client/ClientLoading.cpp` and the member default in `apps/client/GameClient.h`. A project that wants the old loading
  (every model program linked before the first map frame) sets `"shaderWarmup": "all"`. MCP `build_start` description,
  `docs/startup-loading.md` and skill `aiverse-release-build` step 3d say so.
- Browsers with `KHR_parallel_shader_compile` (desktop Chrome, Safari) and native builds are unaffected (`needsSlicedLoadingShaderWarmup`).
- `tests/build/web-shader-warmup/settings.cpp` (landed on main in #445 together with `.gitignore` `!/tests/build/`) now expects
  the new default and checks `kWebShaderWarmupDefault`.

## Tests

Stage 1, commit 8486d432cf (Linux container, real runs):
- `tests/build/web-shader-warmup/settings.cpp` with the workflow command (c++ -std=c++20 -Wall -Wextra -Werror): PASS.
- Emscripten 6.0.13 Release web client with the CI flags (`-DCMAKE_COMPILE_WARNING_AS_ERROR=ON`), no warmup flag:
  builds; CMake cache `AIVERSE_WEB_SHADER_WARMUP=after-first-frame`.
- `platform/web/smoke.mjs`, headless Chromium/SwiftShader, skirmish valley (5 types):
  - with KHR_parallel_shader_compile: passed.
  - `AIVERSE_SMOKE_NO_PARALLEL_SHADER_COMPILE=1`, default build: assets ready 199.9 ms, `shader warmup after first frame: 5 types`,
    first map frame 3227 ms, then `... done`; passed with a normal frame (docs/evidence/web-shader-warmup-default/no-khr-default.png).
  - same, URL `?shader-warmup=all` (previous default): assets ready 662 ms, first map frame 6586 ms; passed.
- NOT RUN: real Android devices (Nord 2), Mac/Windows native builds (the native path ignores the option).

## Next
- MACRO close-up shadow stair steps (roadmap render/macro-shadow-artefacts) on the same branch.

