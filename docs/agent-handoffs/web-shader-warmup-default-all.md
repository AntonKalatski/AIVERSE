# web-shader-warmup-default-all — handoff

Owner: build (client loading). Roadmap `build/web-shader-warmup-default-all` (4.1.0). Issue #427.

The owner chose to return the web shader warmup default to `all` after VirtualMaestro's Nord 2 measurement
(#427, main d6517e9330, skirmish valley): `after-first-frame` showed the first map frame at 4.3 s instead of 7.1 s,
but the next 3.3 s held 8 frames of 0.3-0.8 s (2-3 FPS); both modes became smooth at about the same time
(7.6 s vs 7.45 s). No bind was skipped in either mode.

## Changes

- `tools/aiversebuild/WebShaderWarmup.h` `kWebShaderWarmupDefault="all"`; `platform/cmake/WebShaderWarmup.cmake`
  cache default `all`; `apps/client/ClientLoading.cpp` fallback define 0; `apps/client/GameClient.h` default
  `ShaderWarmup::All`; MCP `build_start` description says default all.
- `tests/build/web-shader-warmup/settings.cpp` expects `all`.
- `docs/startup-loading.md`, `skills/workflow/aiverse-release-build/SKILL.md` step 3d: `all` is the default; the
  hitch of `after-first-frame` on phones is described.
- Devlog: the unreleased entry `2026-12-12-web-warmup-default` and its media are removed; the roadmap item is renamed
  to `web-shader-warmup-default-all` (target 4.1.0); `docs/devlog/live/` regenerated.

## Evidence

- `c++ -std=c++20 -Wall -Wextra -Werror -I. tests/build/web-shader-warmup/settings.cpp engine/data/Json.cpp engine/core/Fixed.cpp`: PASS.
- Not run: a web build with the new default; Mac quick gate.
