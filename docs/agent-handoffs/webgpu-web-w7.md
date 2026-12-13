# webgpu-web — W7 handoff (Studio, MCP, skill, devlog; W6 moved to 4.2)

Branch: claude/project-thread-s1a6d5 (this handoff is in the same commit as the stage; the squash commit in main
names it). Owner: render + web platform; Studio/MCP surfaces. Details: docs/webgpu.md, "W6 moved" and "W7 result".

## What changed
- tools/aiversebuild/WebGraphics.h (new): game.json graphics.web + <project>/webgpu/shaders.wgslpack -> web build
  CMake variables; used by tools/aiversebuild/main.cpp (web target) and apps/editor/core/Workspace.cpp.
- apps/editor/core/Workspace.cpp: op `web_graphics`; apps/studio-native/StudioTools.h, StudioAgentHistoryPolicy.h
  list it with the project tools.
- apps/studio-native/StudioSession.cpp: `studio.buildWebGraphics`, `studio.buildInfo.webGraphics(+Revision)`.
- apps/studio-web: panels/BuildWebGraphics.tsx + buildWebGraphicsLogic.ts, BuildPanel (target web), types.ts,
  tests/buildWebGraphics.test.mjs (in test:shell).
- engine/gfx/webgpu/GfxWebGPU.cpp: `?webgpucompute=1` diagnostic opt-in for compute in non-ASYNCIFY builds.
- skills/visuals/aiverse-webgpu/SKILL.md, tools/skills/catalog.py entry, skills/catalog.json regenerated.
- docs/devlog/entries/2026-12-13-webgpu-web.json + media, systems.json (webgpu-web done, webgpu-render-tier 4.2.0),
  docs/devlog/live regenerated (`build.py feed`).
- tests/webgpu/web_graphics_settings.cpp + CTest webgpu_web_graphics_settings; tools/mcp/test_web_graphics_stdio.py.

## Evidence (cloud container, 2026-12-13)
- CTest webgpu_glsl_prepare, webgpu_wgsl_pack, webgpu_web_graphics_settings: 3/3 passed (Linux).
- `python3 tools/mcp/test_web_graphics_stdio.py build/aiversemcp`: PASS. `tools/mcp/audit_registry.py`: PASS.
- apps/studio-web: `tsc --noEmit` clean; node tests buildWebGraphics + buildSize 4/4 pass. Card captured from the
  real component and theme (Vite + Chromium, no console errors): docs/evidence/webgpu-web/studio-web-graphics-*.png.
- `c++ -fsyntax-only` on apps/studio-native/StudioSession.cpp: OK (Studio is not built on Linux).
- aiversebuild web Release of a copy of demos/order-upgrade with webgpu/shaders.wgslpack: exit 0, "Web graphics: WebGPU by default, WebGL2 fallback"; output has shaders.wgslpack; index.wasm 12.1 MB (WebGPU backend included); the page opened without ?gfx= reached the menu on WebGPU (menu footer "web · WebGPU google swiftshader"), 0 pack misses.
- `python3 tools/skills/catalog.py check` + `tools/skills/audit.py`: 0 errors. `tools/site/build.py check`: 0 errors.
- Not run: Studio on Mac/Windows (Mac gate after landing), Safari/Firefox/Android browsers (set in project files).

## Next
4.2: roadmap `webgpu-render-tier` (WebGPU render tier: compute GI, shadows, GPU culling; async in-game twins;
audio-notes precision under browser fast math). Device checks of webgpu-game-web/ via the Mac thread.
