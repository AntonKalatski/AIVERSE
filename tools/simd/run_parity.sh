#!/bin/sh
# SIMD parity on every backend this machine can run (docs/simd.md). Run from the repository root.
#   x86-64: GCC and Clang (scalar, SSE2, AVX2 when the CPU has it)
#   NEON:   aarch64 cross GCC and Clang under qemu-aarch64 (Linux), or natively on an arm64 Mac/Linux
#   WASM:   em++ -msimd128 under node (and a scalar-only build without -msimd128)
# A toolchain that is missing prints NOT RUN for its backend; any parity failure exits non-zero.
# Usage: tools/simd/run_parity.sh [bench]   (bench: also run tests/simd/simd_bench.cpp on each target)
set -u
OUT=${TMPDIR:-/tmp}/aiverse-simd-parity
mkdir -p "$OUT"
TESTS="spatial_query_simd_tests grid_simd_tests nav_step_mask_tests neighbor_simd_tests"
[ "${1:-}" = bench ] && TESTS="$TESTS simd_bench"
FLAGS="-std=c++20 -O2 -Wall -Wextra -I."
fail=0
run() { # label, compile command prefix, runner, extension
    label=$1; cc=$2; runner=$3; ext=$4
    for t in $TESTS; do
        bin="$OUT/$t-$label$ext"
        if ! $cc $FLAGS "tests/simd/$t.cpp" -o "$bin" >"$OUT/$t-$label.build.log" 2>&1; then
            echo "FAIL $label $t: compile (see $t-$label.build.log)"; fail=1; continue
        fi
        printf '%s %s: ' "$label" "$t"
        if ! $runner "$bin"; then fail=1; fi
    done
}
have() { command -v "$1" >/dev/null 2>&1; }
host=$(uname -m)
if [ "$host" = x86_64 ]; then
    if have g++; then run x86-gcc "g++" "" ""; else echo "NOT RUN x86-gcc"; fi
    if have clang++; then run x86-clang "clang++" "" ""; else echo "NOT RUN x86-clang"; fi
    if have qemu-aarch64 && have aarch64-linux-gnu-g++; then
        run neon-gcc "aarch64-linux-gnu-g++ -static" "qemu-aarch64" ""
        if have clang++; then run neon-clang "clang++ --target=aarch64-linux-gnu -static" "qemu-aarch64" ""; else echo "NOT RUN neon-clang"; fi
    else echo "NOT RUN neon (needs qemu-aarch64 and aarch64-linux-gnu-g++)"; fi
else
    if have c++; then run "$host-native" "c++" "" ""; else echo "NOT RUN $host-native"; fi
fi
if have em++ && have node; then
    run wasm-simd128 "em++ -msimd128 -sALLOW_MEMORY_GROWTH=1" "node" ".js"
    run wasm-scalar "em++ -sALLOW_MEMORY_GROWTH=1" "node" ".js"
else echo "NOT RUN wasm (no em++/node)"; fi
[ $fail = 0 ] && echo "SIMD parity: PASS" || echo "SIMD parity: FAIL"
exit $fail
