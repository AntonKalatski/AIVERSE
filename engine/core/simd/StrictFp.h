#pragma once
// Strict IEEE float evaluation for SIMD kernels and their scalar references (docs/simd.md).
// Float kernels: put AIVERSE_SIMD_STRICT_FP first in the body of the scalar reference and of every vector path,
// and AIVERSE_SIMD_NO_CONTRACT before the function, so no compiler fuses a*b+c into one FMA in one path and not in
// the other (clang/Apple clang/NDK/emscripten honour the pragma; GCC fuses only where FMA is baseline, AArch64).
#if defined(__clang__)
# define AIVERSE_SIMD_STRICT_FP _Pragma("clang fp contract(off)")
#else
# define AIVERSE_SIMD_STRICT_FP
#endif
#if defined(__GNUC__) && !defined(__clang__) && defined(__aarch64__)
# define AIVERSE_SIMD_NO_CONTRACT __attribute__((optimize("fp-contract=off")))
#else
# define AIVERSE_SIMD_NO_CONTRACT
#endif
