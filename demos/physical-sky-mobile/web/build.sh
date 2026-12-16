#!/bin/sh
set -eu
out=${1:?pass an external demo output directory}
src=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
root=$(CDPATH= cd -- "$src/../../.." && pwd)
mkdir -p "$out"
compiler=$(command -v "${EMXX:-em++}")
# Match the engine WebAssembly default in this standalone compile and link.
case "${AIVERSE_WEB_SIMD:-ON}" in
  ON) set -- -msimd128 ;;
  OFF) set -- ;;
  *) echo "AIVERSE_WEB_SIMD must be ON or OFF" >&2; exit 2 ;;
esac
"$compiler" "$@" "$src/sky.cpp" "$root/engine/render/PhysicalSky.cpp" "$root/engine/gfx/gl/GfxGL.cpp" \
  -I"$root" -std=c++20 -Oz -DNDEBUG -ffile-prefix-map="$root"=. --no-entry \
  -sMIN_WEBGL_VERSION=2 -sMAX_WEBGL_VERSION=2 -sMODULARIZE=1 -sEXPORT_ES6=1 \
  -sENVIRONMENT=web -sALLOW_MEMORY_GROWTH=1 -o "$out/engine.js"
cp "$src/index.html" "$src/viewer.js" "$out/"
sdk=$(dirname "$compiler")
cat "$root/LICENSE" "$sdk/LICENSE" "$sdk/system/lib/libcxx/LICENSE.TXT" \
  "$sdk/system/lib/libc/musl/COPYRIGHT" | tr -d '\r' > "$out/THIRD_PARTY_NOTICES.txt"
