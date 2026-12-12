#!/usr/bin/env bash
# Builds the WebXR host browser test with Emscripten (emcc on PATH). Usage: tests/xr/web/build.sh <out-dir>
set -euo pipefail
root="$(cd "$(dirname "$0")/../../.." && pwd)"
out="${1:?output directory}"
mkdir -p "$out"
em++ -std=c++20 -O1 -Wall -Wextra -Werror -DAIVERSE_WEB_XR=1 -I "$root" -I "$root/libraries/include" \
  "$root/tests/xr/web/webxr_host_test.cpp" "$root/engine/platform/web/WebXrHost.cpp" \
  "$root/engine/core/Fixed.cpp" "$root/engine/data/Json.cpp" \
  --pre-js "$root/engine/platform/web/webxr.js" \
  -sMIN_WEBGL_VERSION=2 -sMAX_WEBGL_VERSION=2 -sEXPORTED_FUNCTIONS=_main,_malloc,_free \
  -sEXPORTED_RUNTIME_METHODS=ccall -sALLOW_MEMORY_GROWTH=1 -sEXIT_RUNTIME=0 \
  --shell-file "$root/tests/xr/web/shell.html" -o "$out/index.html"
