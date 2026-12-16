#!/bin/sh
# Tiny renderer sample. Run from repository root with the Emscripten SDK active.
set -eu
[ "$#" = 3 ] && [ "$1" = --target ] && [ "$2" = web ] || { echo "usage: build.sh --target web OUTPUT"; exit 2; }
out="$3"
mkdir -p "$out"
em++ -std=c++20 -I. -O2 -msimd128 -fno-fast-math -ffp-contract=off -DNDEBUG \
    -ffile-prefix-map="$PWD"=. -sMIN_WEBGL_VERSION=2 -sMAX_WEBGL_VERSION=2 \
    -sALLOW_MEMORY_GROWTH -sENVIRONMENT=web \
    demos/liqua-optics/main.cpp engine/core/Fixed.cpp engine/gfx/gl/GfxGL.cpp engine/fluid/LiquaRender.cpp \
    -o "$out/index.js"
cp demos/liqua-optics/index.html "$out/"
