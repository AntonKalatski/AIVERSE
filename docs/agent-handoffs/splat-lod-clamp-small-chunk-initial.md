# Splat LOD keep count never clamps with min > max

Base: main at 91db1ef14a. Branch `fix/splat-lod-clamp-small-chunk`, code commit
b660425509984f67e9bfb54596e798695036bf10.

## Problem

`projectSplatCpu` (`engine/render/splat/SplatProject.h`) computed the chunked LOD keep count with
`std::clamp(std::ceil(...), float(kSplatLodMinCount), ccount)`, where `kSplatLodMinCount` is 16 and `ccount` is the
number of splats in the chunk. Chunks hold 256 splats, but the last chunk of a cloud holds `count % 256`. With 1 to 15
splats in it, `ccount < 16`, so `std::clamp` got `min > max`: undefined behaviour, and MSVC Debug stops with
"invalid bounds arguments passed to std::clamp". The GLSL twin in `engine/render/splat/GpuSplatProject.h` had the same
`clamp(., 16.0f, ccount)`, and GLSL `clamp` is undefined when `minVal > maxVal`.

In Release builds the old CPU code happened to return the same value as the fix (the standard libraries return `min`
there, and the chunk check then keeps every splat), so the visible failure is the Debug assert and the undefined GLSL
result on the GPU path.

## Change

- `engine/render/splat/SplatProject.h`: `k = std::min(std::max(std::ceil(...), float(kSplatLodMinCount)), ccount)`.
- `engine/render/splat/GpuSplatProject.h`: `k = min(max(ceil(...), 16.0f), ccount)` in the shader body.
- For chunks of 16 or more splats the result is the same as before; a shorter chunk keeps all of its splats.

## Test

`tests/render/splat_project.cpp`: a new case builds a 10-splat cloud (one chunk of 10), projects it with chunked LOD
0.002 and checks that all 10 splats are visible.

Windows, MSVC (Visual Studio 17 2022, x64, Debug), target `aiverse_splat_project_tests` only.

Before the fix (test case alone):

```
Debug Assertion Failed!
Expression: invalid bounds arguments passed to std::clamp
```

After the fix (exit code 0):

```
splat_project chunks: visible 3536, culled-by-chunk 1 of 20 chunks, LOD 0.002 keeps 3362
splat_project: ok
```

Linux CI on the fork (gcc, GPU tests on lavapipe/Mesa): `splat_project` passed (0.01 s), `splat_gpu_gles` passed (4.21 s),
`splat_gpu_vulkan` passed (7.08 s); the GPU runs compare the GLSL twin with the CPU reference, LOD cases included.

## Not run

- The GPU twin on real GPUs (Vulkan, GLES, Metal); the Linux CI run above covers Vulkan and GLES on lavapipe/Mesa.
- macOS, iOS, Android, web; the Mac quick gate.

## Next step

Review; squash into main.
