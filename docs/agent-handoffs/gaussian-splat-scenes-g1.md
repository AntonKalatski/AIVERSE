# gaussian-splat-scenes — stage G1 handoff (importers)

Branch: `claude/project-thread-gn64qd`. Stage commit: `07410af59a64efbbdb0d39b41c6300ffddc3d781`.

## What changed
- `engine/render/splat/SplatCloud.h`: SplatCloud (SoA, engine space RUB), `evalSplatSh` (3DGS basis, CPU
  reference for G2), `reflectAxes` (diagonal axis flips: p -> M p, quaternion v -> det(M) M v, SH parity),
  `canonicaliseRotations`, `dropInvalidSplats`, `splatBounds`.
- `engine/render/splat/SplatImport.{h,cpp}`: `importSplats`, `detectSplatFormat`, `isGaussianSplatPly`,
  PLY decoder (ascii / binary LE / BE, any scalar types, SH 0-3, red/green/blue fallback), `.splat` decoder.
- `engine/render/splat/SplatSpz.cpp`: SPZ v1-3 (gzip via static stb zlib) and v4 (zstd, TOC) decoder.
- `CMakeLists.txt`: target `aiverse_splat` (links `aiverse_zstd_dec`), test `splat_import` (label SPLAT).
- `docs/splats.md`, manifest, feature policy entry.

## Tests (real)
- `build/aiverse_splat_import_tests` on Linux x86-64 (gcc, Release) at the stage commit: PASS
  (`docs/evidence/gaussian-splat-scenes-g1-import.json`). Mutation check: breaking one SH parity entry or
  tightening the SPZ position tolerance 10x makes the test fail.
- Compiles warning-free with gcc and clang `-Wall -Wextra -Wpedantic -Werror`.
- Guards: `tools/compute/check_twin_catalog.py` OK, `tools/layers/check_layers.py` OK,
  `tools/numeric/check_numeric_mode.py` OK, `check_feature.py` 0 errors.
- NOT RUN: Mac, Windows (MSVC), Android, web builds of `aiverse_splat`; real scanner files (only files written
  by the test with the reference encodings).

## Limits
- Compressed (chunked) PLY from SuperSplat is refused with an error (planned G7).
- SPZ extensions (e.g. coordinate-system extension) are ignored with a warning; data read as RUB.
- SH degree 4 is cut to 3.

## Next (G2)
Projection kernel: CPU reference `SplatProject.h` (EWA 2D conic, SH colour, 16-bit depth key) + GPU twin
`GpuSplatProject.h` (Metal/GLSL from one body), sort through `engine/spatial/GpuRadixSort.h`; parity fixture
on Vulkan (lavapipe in the cloud) and catalog rows `splat.project`, `splat.sort`.
