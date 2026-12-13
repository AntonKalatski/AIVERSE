# Web builds drop Metal (MSL) shader text — issue #332, option 1

Owner: render. Branch `claude/project-thread-mm3bcr`, base main 9792a868.

## Change

- `engine/gfx/MetalShaderSource.h`: `AIVERSE_MSL_SOURCE(...)` expands to `""` under `__EMSCRIPTEN__` and to its argument elsewhere.
- Every MSL raw string literal in code that is active on web (not already behind `#if defined(__EMSCRIPTEN__)`) is wrapped, and so is every `AIVERSE_MSL_*` text macro at its definition (adjacent concatenations collapse to `""` on web). 156 files, 223 wraps, done mechanically by a scanner that simulates the `__EMSCRIPTEN__` preprocessor branches and skips literals that also carry GLSL markers.
- Follow-up commit: `engine/render/GpuSceneDrawCommands.h` (6.7 KB) and `engine/render/ReflectionProbeShaders.h` prefilter (3.9 KB), which the scanner missed.
- Left as is: short generated prefixes such as `"#include <metal_stdlib>\n..."` built at run time (ColorSpace, TextureGraphGpu, Prisma, DDGI kernels) — a few hundred bytes each.

## Tests

- `g++ -std=c++20 -fsyntax-only` on all changed files (headers through a one-line TU), with and without `-D__EMSCRIPTEN__`: results identical to main (298 pass, the same 14 fail on main for missing third-party headers).
- Emscripten 6.0.13 Release web client, CI flags (`-DCMAKE_COMPILE_WARNING_AS_ERROR=ON`, editor/tools/tests/headless off): builds clean. `index.wasm` 13,251,592 bytes (gzip -9 5,305,841). Strings left in the wasm with `metal_stdlib`: 9, about 11 KB, of which 10.6 KB removed by the follow-up commit; the rest are run-time prefixes under 200 bytes.
- `platform/web/smoke.mjs` in headless Chromium, with and without KHR_parallel_shader_compile: passed (first map frame 9.0 s, 2600 distinct colours).
- Not run here: baseline wasm build for an exact before/after byte count, Mac Metal run. The macro is the identity on Apple, so Metal text is unchanged there.

## Next

CI web job on main; measure `index.wasm` against main 9792a868.
