#!/usr/bin/env bash
# Records, translates and packs the WebGPU programs of a web game build (docs/webgpu.md, W3).
#
#   tools/webgpu/record_pack.sh $WEB_BUILD $CORPUS $TINT $GLSL_TOOL [query ...]
#
# $WEB_BUILD  web build directory of the game (AIVERSE_WEBGPU=ON), served from localhost by the recorder
# $CORPUS     shader corpus directory, kept between runs (only new programs are added)
# $TINT       Tint executable (github.com/google/dawn, target `tint`)
# $GLSL_TOOL  aiverse_glsl_webgpu_spv from a host build
# query       extra URL parameters per recording run, e.g. '' (menu) and '&map=0&spectate' (a match)
#
# Each query is recorded until a run finds no new program. The pack is written to $WEB_BUILD/shaders.wgslpack,
# where the page fetches it on WebGPU; pass the same file to CMake as AIVERSE_WEBGPU_PACK to keep it on relink.
set -euo pipefail
build=$1 corpus=$2 tint=$3 tool=$4; shift 4
[ $# -gt 0 ] || set -- '' '&map=0&spectate'
here=$(cd "$(dirname "$0")" && pwd)
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
mkdir -p "$corpus"
pack() {
    python3 "$here/wgsl_corpus.py" --corpus "$corpus" --out "$work/wgsl" --tint "$tint" --glsl-tool "$tool" >/dev/null || true
    python3 "$here/wgsl_pack.py" --wgsl "$work/wgsl" --out "$build/shaders.wgslpack"
}
for q in "$@"; do
    for run in 1 2 3 4 5 6; do
        out=$(node "$here/record_misses.mjs" --dir "$build" --corpus "$corpus" --seconds 60 ${q:+--query "$q"})
        echo "$out" | grep -E 'misses this run'
        echo "$out" | grep -q 'new pairs written: 0' && break
        pack
    done
done
[ -f "$build/shaders.wgslpack" ] || pack
