# Shipped build size

Packaged games should download and install as little as possible on every target. This page lists what a
packaged build is made of, what `aiversebuild` already does to keep it small, and the settings a project can
change. Target: release 4.1.0.

## What a build is made of

Measured on the `demos/order-upgrade` demo (a small top-down map with native rules), main `0bbe8a78`,
`aiversebuild --config Release`. Sizes are bytes on disk; for web the brotli column is what a browser downloads
from a server that compresses.

| Target | Part | Size | Notes |
|---|---|---|---|
| web | `index.wasm` | 13.75 MB (brotli 4.08 MB, gzip 5.49 MB) | `-Oz` + LTO already (`AIVERSE_WEB_OPTIMIZE_SIZE`). Code 11.5 MB, data 2.2 MB (0.8 MB of it GLSL text). |
| web | `index.wasm`, `packaging.engineModules: ["auto"]` | 11.50 MB (brotli 3.35 MB) | −16 % on disk, −18 % download, same game. |
| web | `index.data` (content pack) | 2.0 MB | 1.6 MB of it is the PHYSIS fire and smoke flipbooks every game ships. |
| web | `index.js` | 166 KB | |
| linux | executable | 63.6 MB | GCC `-O3`, no section GC, full symbol table (8 MB). 1.0 MB of Metal shader text that Linux never compiles. |

The bulk of every binary is engine code that the packaged client links whether or not the game uses it, so the
largest single lever is the module selection below.

## What `aiversebuild` does for a Release build

`packaging.optimizeSize` (default `true`; also per target under `packaging.targets.<target>`) turns on CMake
`AIVERSE_RELEASE_SIZE` for packaged Release clients. Debug is never size-optimised (LivePatch, MARKUP, the Agent
Bridge and debuggers need the symbols). It adds:

- **Unreached code and data removed.** `-ffunction-sections -fdata-sections` with `--gc-sections` (ELF: Linux,
  Android, MinGW) or `-dead_strip` (macOS, iOS); identical code folding (`--icf=safe`) where the linker is lld
  (Android). MSVC keeps `/OPT:REF /OPT:ICF` even when a PDB is requested. Web already links with `-Oz` and LTO.
- **Symbols stripped.** The same hidden visibility and symbol-table strip as the protected build
  (`AIVERSE_PROTECT_STRIP`, [protected build](protected-build.md)); the two share one CMake block. On Android
  hidden visibility also removes every engine function from the exported symbol table of `libmain.so`, which
  otherwise keeps them alive through `--gc-sections`.
- **Foreign shader text removed.** Metal (MSL) source is compiled only by the Metal backend on Apple platforms.
  Web always replaced it with an empty literal; with `AIVERSE_RELEASE_SIZE` Android, Windows and Linux clients do
  the same (`AIVERSE_STRIP_FOREIGN_SHADERS`, `engine/gfx/MetalShaderSource.h`). Wrap new Metal source in
  `AIVERSE_MSL_SOURCE(...)`, or gate a block with `#if !AIVERSE_MSL_SOURCE_KEPT`; never with a platform macro.
- **Android: one ABI in Release.** The APK carries `arm64-v8a` only; Debug adds `x86_64` for the emulator.
  `packaging.targets.android.abis` lists them explicitly, for example `["arm64-v8a", "x86_64"]`.

Editor, tools and test builds are unchanged.

Studio: Build panel → **Size** card (optimise Release size, select engine modules automatically — off writes
`["all"]` — and Android `x86_64` for the emulator).

## What a project can do

- **Engine modules.** Since 4.1.0 a project without `packaging.engineModules` is built as `["auto"]`: only the
  optional modules the project's data needs ([overview](overview.md#split-builds-and-content-download)).
  `["all"]` links every optional module, as before 4.1.0; name a module explicitly
  (`["auto", "spine"]`) when only a script uses it. Under `auto` the Vulkan backend (with glslang and the SPIR-V optimizer, about
  7 MB of a Linux client: SPIRV-Tools 5.0 MB, glslang 1.9 MB) is linked only when `game.json` `"graphics"`
  asks for Vulkan on that target; other projects run on OpenGL as before.
- **Per-file rules.** `packaging.files` excludes files, sets their zstd level, shrinks images or compresses them
  to ASTC for mobile ([game format](game-format.md)).
- **Split builds.** Ship only what the game needs to start and download the rest
  ([overview](overview.md#split-builds-and-content-download)).

## Plan for 4.1.0

Ordered by payoff per effort. Savings are measured where stated, otherwise expected.

1. **Linker and strip (this page, done in branch):** section GC, symbol strip, Metal text outside Apple,
   arm64-only Android Release. Linux measured below; Android expected: half of the native code in the APK from
   the ABI alone.
2. **Module selection by default (done in branch):** `auto` for every project without a list (user decision),
   Vulkan only when `"graphics"` asks for it, Studio Size card. Measured: web −18 % download, Linux client with
   Stage 1 37.0 MB instead of 65.7 MB. Next: narrower detection (native project code keeps every world-space and
   voxel host).
3. **Engine assets on demand:** ship the PHYSIS fire and smoke flipbooks only to projects that can start a fire,
   subset the UI font. Measured: 1.6 MB of the demo's 2.0 MB pack.
4. **Web delivery:** brotli and gzip copies next to the files, transfer sizes in the size report, JavaScript
   minification.
5. **Shader text per backend:** GLSL text out of Metal-only Apple builds, Vulkan GLSL out of builds without
   Vulkan, precompiled SPIR-V instead of runtime glslang where Vulkan is on.
6. **Deeper module boundaries:** gate further engine subsystems (water, weather, terrain detail, GI) behind the
   module selection with their owners.
