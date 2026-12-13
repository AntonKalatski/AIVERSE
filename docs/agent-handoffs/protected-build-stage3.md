# Protected build — Stage 3: symbol stripping and web wasm strip

Owner: pack / build. Feature manifest: `docs/features/protected-build.json`. Roadmap: build / `protected-build`
(in-progress). Builds on Stage 2 (`protected-build-stage2.md`, offline key + `--protect`, landed to main `45c8b39e`).

## What Stage 3 does

Under protection, make a shipped binary harder to read. Gated by the new CMake option `AIVERSE_PROTECT_STRIP`,
which `aiversebuild` sets to `ON` whenever protection is on and to `OFF` otherwise. Never touches Debug and leaves
unprotected builds byte-for-byte unchanged.

- Compile with `-fvisibility=hidden -fvisibility-inlines-hidden` (non-Debug) so internal symbols are not exported.
  Symbols that must stay visible keep `attribute((visibility("default")))`; Android JNI entry points are
  `JNIEXPORT` (= default visibility) and survive, so the `.so` still loads.
- Strip the symbol table at link:
  - web (Emscripten): `-g0` — drops the wasm name/debug sections that give a reverser readable function names.
  - macOS/iOS (Mach-O): `LINKER:-x` — removes local symbols (on top of the existing `-dead_strip`).
  - Linux/Android (ELF): `LINKER:-s` — strips `.symtab`/`.strtab`; the dynamic symbol table (JNI exports) stays.
  - Windows (MSVC): nothing added; Release already omits the symbol table.
- `aiversebuild`: `protectVar()` now also emits `-DAIVERSE_PROTECT_STRIP=ON|OFF` alongside the Stage 2
  `-DAIVERSE_PROTECTED_KEY`, so a cached (unprotected) CMake tree is restored to default on reconfigure.

## Changed paths

CMakeLists.txt, tools/aiversebuild/main.cpp, docs/features/protected-build.json (handoff dimension),
docs/agent-handoffs/protected-build-stage3.md.

## Verification (Linux x86_64, this branch)

- Standalone CMake micro-project reproducing the option (an internal function + an
  `visibility("default")` exported API): with `AIVERSE_PROTECT_STRIP=OFF` the binary runs and `nm` shows the
  internal symbol; with `ON` the binary still runs correctly and `nm` reports "no symbols" (fully stripped).
  Confirms the compile/link flags work on the Linux toolchain and do not break execution.
- `g++ -fsyntax-only` of `tools/aiversebuild/main.cpp` — exit 0.

## NOT RUN here (hand to the Mac thread / devices)

- **Mac quick gate on the merged tree is mandatory before main** — full `aiverse_tests` build and pass on Mac.
- A full protected native build per platform (client links with visibility+strip) is not compiled here — too
  heavy for Linux cloud; the Mac gate compiles everything. In particular verify on device that an Android `.so`
  built with `AIVERSE_PROTECT_STRIP=ON` still loads (JNI `JNIEXPORT` symbols exported) and a web build still
  boots with `-g0`.

## Next stages

- Later: `server` keySource (online activation), TOC encryption, integrity self-check (contentHash) + build
  signature, Studio BuildWindow UI (protection + obfuscation toggles with mode descriptions), native-module
  LLVM obfuscation (O-MVLL / Pluto) for marked modules.
