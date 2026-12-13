# webgpu-web — W5 handoff (WebGPU by default, GPU timers, device loss, pack freshness)

Branch: claude/project-thread-s1a6d5 (this handoff is in the same commit as the stage; the squash commit in main
names it). Owner: render (engine/gfx) + web platform. Details: docs/webgpu.md, "W5 result".

## What changed
- engine/platform/GraphicsSettings.h: "webgpu"/"webgl2" are valid game.json graphics names; `wantWebGPU` order
  ?gfx= -> game.json -> `kWebGPUByDefault` (AIVERSE_WEBGPU_DEFAULT, set by CMake when AIVERSE_WEBGPU_PACK is given).
- engine/platform/web/PlatformWeb.cpp: lost WebGPU device -> reload with ?gfx=webgl2 (was an in-place re-init the
  game client cannot do), same path as a pack miss.
- engine/gfx/webgpu/GfxWebGPU.cpp: GPU pass timeline with timestamp queries (enable/label/take), device-lost
  callback also on Destroyed, g_live cleared in the destructor.
- tests/webgpu/webgpu_smoke_app.cpp + tools/webgpu/smoke.mjs: timeline check. tests/tests_gameplay_kits.cpp:
  web graphics settings cases. tools/webgpu/record_misses.mjs: --gfx, --lose-device, --fail-on-miss.
  tools/web/smoke.mjs: --webgpu.

## Evidence (cloud container, headless Chromium on SwiftShader, 2026-12-13)
- Game build (AIVERSE_WEBGPU=ON, pack, -DCMAKE_COMPILE_WARNING_AS_ERROR=ON): ninja all exit 0.
- No ?gfx=: settled webgpu, match drawn. --lose-device 40: "WebGPU device lost; reloading on WebGL2", match drawn.
- tools/webgpu/smoke.mjs: PASS webgpu (timeline=2), PASS fallback-no-navigator-gpu, PASS webgl2.
- tools/web/smoke.mjs --webgpu --ready 'first menu frame': default cold 3.76 s / repeat 3.73 s; ?gfx=webgl2 3.98 / 3.77 s.
- Native aiverse_tests graphics_setting_from_game_json_and_command_line: 16 checks, 0 failed (Linux).
- Not run: Safari / Firefox / Android Chrome on hardware (build in project files webgpu-game-web/ for the Mac
  thread), Mac quick gate (after landing).

## Next
W6: compute in the game build (hosts that block on GPU fences must not run on WebGPU without ASYNCIFY), SpectraFx
policy for WebGPU, audio-notes precision under browser fast math. W7: Studio, MCP, skill, devlog, roadmap, feed.
