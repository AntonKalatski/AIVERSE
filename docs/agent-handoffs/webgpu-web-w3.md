# webgpu-web — W3 handoff (WGSL pack ships with the build)

Branch: claude/project-thread-s1a6d5, commit after aed6eabe (this handoff is in the same commit as the stage;
the squash commit in main names it). Owner: render (engine/gfx) + web platform. Details: docs/webgpu.md, "W3 result".

## What changed
- engine/gfx/webgpu/WgslPack.h: format 2 (shared stage modules `M`, programs by module number), format 1 still read.
- tools/webgpu/wgsl_pack.py: writes format 2, dedupes modules, prefers `*.min.wgsl`; wgsl_corpus.py writes Tint
  `--minify` copies; validate_wgsl.mjs skips them.
- engine/gfx/webgpu/GfxWebGPU.cpp + WebGPU.h: pack fetched from `shaders.wgslpack` next to index.html in parallel
  with the device request (preloaded `/shaders.wgslpack` wins); no/unusable pack -> WebGL2; pack miss outside
  `?wgslrecord` -> `webGPUWantsWebGL2()`.
- engine/platform/web/PlatformWeb.cpp: on `webGPUWantsWebGL2` reload with `?gfx=webgl2` (game client init is not
  re-entrant: an in-place restart aborted on a C++ throw). Single quotes inside EM_ASM blocks replaced by double
  quotes here, in GfxWebGPU.cpp and engine/splash/SplashScreen.cpp (CI -Werror hardening; the CI failure itself
  was fixed by 24997681).
- CMake `AIVERSE_WEBGPU_PACK`: copied next to index.html (POST_BUILD) instead of preloaded into index.data.
  tools/aiversebuild/main.cpp and tools/web/stage_static.py carry `shaders.wgslpack`.
- tools/webgpu/record_pack.sh (record -> translate -> pack loop), record_misses.mjs `--play 1` + "settled:" line.

## Evidence (cloud container, headless Chromium WebGPU on SwiftShader, 2026-12-13)
- Pack 4,128,712 B (gzip 929,798) -> 1,836,379 B (gzip 580,452); 107 programs, 86 modules; match on WebGPU, 0 misses.
- `record_misses.mjs --play 1 --query '&map=0&spectate'`: pack present -> settled: webgpu; pack removed -> settled:
  webgl2, match drawn; 36 of 107 programs dropped from the pack -> "reloading on WebGL2", match drawn on WebGL2.
- `record_pack.sh` from an empty corpus on a copy of the build: menu 23 programs in one pass, 2 min; with the full
  corpus: menu and match 0 new programs.
- tools/webgpu/smoke.mjs: PASS x3 (preloaded pack path). CTest webgpu_wgsl_pack (formats 1 and 2) passed on Linux.
- Incremental web build of the branch with AIVERSE_WEBGPU=ON and -DCMAKE_COMPILE_WARNING_AS_ERROR=ON: clean.
- Not run: Mac quick gate (requested after landing), real-GPU browsers, apps/renderbench.

## Next
W4: compute pipelines and GPU-twin tests in the browser (compute records `C` already in the pack format).
W5 must solve pack freshness (CI recording with cached Tint, or in-browser translation of misses) before WebGPU
becomes the default.
