# Shipped build size — Stage 1 handoff

Owner: build. Branch `claude/project-thread-6whn87`: stage commit `1f3990c6`, test runner `1fa443dc`, on main `0bbe8a78`. Target release 4.1.0. Feature doc
`docs/build-size.md`, manifest `docs/features/build-size.json`.

## What changed

- `CMakeLists.txt`: new cache option `AIVERSE_RELEASE_SIZE` (OFF by default). It shares the protected-build
  block with `AIVERSE_PROTECT_STRIP` (hidden visibility + `-s` / `-x` / `-g0`, non-Debug only) and adds, for
  non-Debug configs: `-ffunction-sections -fdata-sections` + `--gc-sections` (ELF) or `-dead_strip` (Apple);
  Android `--icf=safe` + `-faddrsig`; MSVC `/OPT:REF /OPT:ICF`; the define `AIVERSE_STRIP_FOREIGN_SHADERS=1`.
  The existing macOS client `-dead_strip` now also applies to the iOS client.
- `engine/gfx/MetalShaderSource.h`: `AIVERSE_MSL_SOURCE(...)` is empty on web (as before) and on non-Apple
  builds with `AIVERSE_STRIP_FOREIGN_SHADERS`; new `AIVERSE_MSL_SOURCE_KEPT` (0/1). 52 shader headers that gated
  Metal-only definitions with `#if defined(__EMSCRIPTEN__)` now use `#if !AIVERSE_MSL_SOURCE_KEPT` (only blocks
  whose every definition is Metal and whose `#else` holds Metal text; mixed GLSL/Metal web gates untouched).
  Ordinary native builds (editor, tools, tests, Apple) compile exactly as before.
- `tools/aiversebuild/BuildSize.h` + `main.cpp`: `packaging.optimizeSize` (default true, per-target override)
  passes `-DAIVERSE_RELEASE_SIZE=ON` for Release on every target, including the Android Gradle arguments.
  Android `abiFilters` come from `packaging.targets.android.abis`, default Release `arm64-v8a`, Debug
  `arm64-v8a` + `x86_64` (`platform/android/template/app/build.gradle` placeholder `@ABI_FILTERS@`).
- `tools/aiversebuild/main.cpp`: engine assets `fx/physis/` (fire, smoke, fireball flipbooks, 1.6 MB PNG) are
  left out of the pack and the loose content unless project data, native code or a generated map mentions
  `physis` / `"generate"` (PHYSIS nature presentation runs only for maps with a `physis` block,
  `engine/physis/PhysisAutoInstall.cpp`). `projectUsesEngineMaterials` now shares the scanner.
- Skill `aiverse-release-build` step 3f; roadmap item `build/build-size` (in-progress, 4.1.0).

## Measurements (real builds, this container: 4 cores, Ubuntu 24.04, GCC 13, emsdk 6.0.13)

Project `demos/order-upgrade`, `aiversebuild --config Release`.

| Build | Result |
|---|---|
| web, main | `index.wasm` 13,753,742 B (brotli q11 4,077,048, gzip 5,493,081), `index.data` 2,005,366, `index.js` 165,562 |
| web, main + `engineModules: ["auto"]` | `index.wasm` 11,502,059 B (brotli 3,350,127) |
| linux, main | executable 63,606,080 B (`.text` 45.3 MB, symbol table ~8 MB, Metal text 1.0 MB) |
| linux, Stage 1 | executable 49,664,696 B (−21.9 %), Metal-like text 0.18 MB left |

Web wasm attribution (`--profiling-funcs` relink): engine render 2.2 MB, game 2.1 MB, libc++ 2.9 MB (mostly
lambda bodies inlined under LTO), RmlUi 0.45 MB, ImGui 0.17 MB.

## Tests

- `c++ -std=c++20 -Wall -Wextra -Werror -I. tests/build/build-size/settings.cpp engine/data/Json.cpp engine/core/Fixed.cpp` → `PASS shipped build size packaging settings`.
- `tests/build/build-size/msl_gate.cpp` with and without `-DAIVERSE_STRIP_FOREIGN_SHADERS=1` → kept / dropped.
- Linux packaged client with `AIVERSE_RELEASE_SIZE=ON` configured, compiled and linked (999/999); not launched
  (no display in the container).
- `aiversebuild --target android --generate-only` on the demo: Gradle project has `abiFilters 'arm64-v8a'` and
  `-DAIVERSE_RELEASE_SIZE=ON`.

## Not verified

Android APK build and device run, iOS/macOS (Metal text must stay: Apple keeps `AIVERSE_MSL_SOURCE_KEPT=1`),
Windows MSVC and MinGW. A launched client after `--gc-sections` + hidden visibility (static registration via
constructors is a GC root, so it is expected to work; the protected build already ran with the same strip on
an Android device). Remaining Metal text (~0.18 MB: `ModelShaders.h`, `SpectraFunctionalRenderShaders.h`,
`SpectraVolumeRenderShaders.h`, `VirtualTextureSampling.h`, parts of `Shaders.h`) uses other patterns.

## Next

Stage 2: `engineModules: ["auto"]` for new projects + a size hint in the report, Studio toggle; Stage 3 web
precompressed copies; then GLSL out of Metal-only Apple builds. See `docs/build-size.md` "Plan for 4.1.0".
