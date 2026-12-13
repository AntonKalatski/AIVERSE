# NEREID mobile water programs: deferred build at startup — issue #329 (option 3), #324

Owner: render (NEREID presentation). Branch `claude/project-thread-mm3bcr`.

## Problem

`Renderer3D::init` built the NEREID mobile blend program (and its lite sibling) with `requireLinkedProgram`, so on WebGL the boot frame waited for each link (`glGetProgramiv` 752 ms on a Galaxy S7, #329). The flag existed only to pick a working LOD variant at init.

## Change

- `gfx::Device::deferredShaderBuild()` (default false; GL returns the `setDeferredShaderBuild` state).
- With deferred builds the candidates are created without `requireLinkedProgram`; the first requested variant is kept.
- `Renderer3D::resolveNereidMobilePrograms(format)`, called each frame before `prepareRippleAtlas` until both are settled: Pending → wait (the draw is skipped as for any pending program); Failed → drop LOD defines with one blocking rebuild, else use `litBlendPipe_`; lite Failed → dropped.
- Eager paths (Metal, Vulkan, `AIVERSE_EAGER_SHADERS=1`) are unchanged.

## Tests

- `em++ -std=c++20 -Wall -Wextra -Werror -fsyntax-only engine/gfx/gl/GfxGL.cpp`: clean. `em++`/`g++` syntax check of `engine/render/Renderer3D.cpp`: clean.
- Emscripten 6.0.13 Release web client with CI flags (`-DCMAKE_COMPILE_WARNING_AS_ERROR=ON`): builds clean.
- `platform/web/smoke.mjs` in headless Chromium (SwiftShader), with and without KHR_parallel_shader_compile: passed, no `[nereid]` build failure lines; first map frame 5.7 s in both.
- NOT RUN here: device timing (Galaxy S7), Firefox timing (#324), Mac. CI web smoke on main covers both KHR paths.

## #324

Browsers without KHR_parallel_shader_compile still build each program when first needed; this change moves the water programs out of init but does not shorten the Firefox total.
