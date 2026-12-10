# The MACRO transparent slab shader compiles again

PR #322. Base: main at f71628def. Code commit 058e920af.

## Problem

`aiverse_macro_appearance_shaders_tests` (`tests/render/macro_appearance_shaders.cpp`) failed on every build with glslang (Windows MSVC in CI):

```
ERROR: 0:1724: 'V' : undeclared identifier
```

The real renderer uses the same injection for "MACRO dielectric slab" materials (`engine/render/Renderer3DModels.cpp`), so those shaders should fail the same way. This was not run: no slab material was rendered.

## Cause

`injectSlabTransmissionShaders` (`engine/render/MacroSlabTransmissionShaders.h`) adds a block right after the tone step, `col = rtsToneScene(...)`. The block uses `V`, `L`, `H`, `ndl`, `D`, `vis`, `sun`, `sh`, `env`, `AB`, `giOcc` and `ds`.

Commit fa999ee7c put the lit path of the model fragment shader (`engine/render/ModelShaders.h`) into `if (unlit) { ... } else { ... } // lit material`. These names are now declared inside the `else` block. The slab block sits after the block closes, so it used them out of scope. `V` was only the first error. The MSL source has the same structure.

Commit b5e75e426 made the test pass the HDR prefix to the GLSL compile, which exposed the error.

## Fix

Only `engine/render/MacroSlabTransmissionShaders.h` changes. The base model shader is unchanged. The injection now makes three more insertions, in GLSL and MSL alike:

1. Before `vec3 col;` (MSL: `float3 col;`): declare `macroSlabLit=false` and one `macroSlab*` copy for each lit value.
2. Before `} // lit material`: set `macroSlabLit=true` and copy the lit values.
3. The existing block after the tone step reads the copies and runs only when `macroSlabLit` is true.

All new code is under `#if AIVERSE_HDR && AIVERSE_Q > 0`, the same guard as the slab block. `D`, `vis`, `env` and `AB` exist only for `AIVERSE_Q != 0`, so the guard covers them.

The copies hold the values at the end of the lit block. The slab block reads the same values as before fa999ee7c, so lit materials get the same result.

Unlit sub-materials (`m_uv1.y` in 0.5..1.5) and `AIVERSE_OPAQUE_UNLIT` never set `macroSlabLit`, so they get no slab effect.

The injection stays all-or-nothing (it edits copies and swaps at the end) and idempotent. All anchors are unique; `replaceAppearanceAnchor` fails on a repeated anchor. The surface G-buffer injection inserts its line before the `} // lit material` line, so it still lands inside the lit block after the slab capture.

## Tests

Windows 11, MSVC 2022, Release, preset `windows-msvc`:

```
cmake --build build/windows-msvc --config Release --target aiverse_macro_appearance_shaders_tests aiverse_macro_analytic_tests -- /m:6
```

- `aiverse_macro_appearance_shaders_tests`: exit 0, "MACRO appearance GLSL ES/GL33/Vulkan shader compile fixtures completed". Before the fix it stopped with `'V' : undeclared identifier`. All later permutations now run and pass.
- `aiverse_macro_analytic_tests`: exit 0, "MACRO analytic and displaced receiver GLSL compile fixtures completed".

No new test. The existing test compiles the injected slab GLSL for ES 300, GL 330 and Vulkan.

Linux x64 gcc, fork CI: both tests build and pass.

## Not run

- macOS / Metal: the MSL source was not compiled. The MSL edit uses the same names as the MSL lit block (`V`, `L`, `H`, `ndl`, `D`, `vis`, `sun`, `sh`, `env`, `AB`, `giOcc`, `ds`).
- A runtime render of a slab material.

## Next step

Compile the MSL permutation on a Mac (the merged-tree Mac quick gate) and look at a slab material in a scene.
