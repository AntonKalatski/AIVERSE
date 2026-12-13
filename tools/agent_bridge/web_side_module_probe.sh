#!/usr/bin/env bash
# LivePatch Stage 37 measurement (docs/livepatch.md, "Stage 37 measured"): can a Web Debug build load an updated
# native module as a WebAssembly side module, and what does that cost?
#
# Builds two Web Debug trees of the same checkout with the emsdk on PATH (emcc, em++, node):
#   static  - the normal Web Debug build (what aiversebuild produces today)
#   dynamic - every object -fPIC, executables linked with -sMAIN_MODULE=1 (dlopen available)
# Then:
#   1. links tests/livepatch/native_hot.cpp (the desktop code:<id> hot reload test) against the dynamic libraries,
#      with engine/game/NativeHotReload.cpp's platform gate opened for Emscripten, builds the v2 pulse module as a
#      -sSIDE_MODULE=1 .wasm and runs the test in node (NODERAWFS);
#   2. prints the size of index.wasm of both game client builds, raw and stripped (llvm-strip --strip-all).
#   Start both builds in Chromium with platform/web/smoke.mjs to check that the dynamic one still plays.
#
# Usage: tools/agent_bridge/web_side_module_probe.sh [BUILD_ROOT]   (default: $BUILD_ROOT or ./build/web-probe)
# Needs the sample templates (python3 tools/pkg/fetch_templates.py). Takes about an hour on 4 cores.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
OUT="${1:-${BUILD_ROOT:-$ROOT/build}/web-probe}"
JOBS="${JOBS:-$(getconf _NPROCESSORS_ONLN 2>/dev/null || echo 4)}"
command -v em++ >/dev/null || { echo "web_side_module_probe: em++ not found (source emsdk_env.sh)"; exit 2; }
mkdir -p "$OUT"
COMMON=(-G Ninja -DCMAKE_BUILD_TYPE=Debug -DAIVERSE_BUILD_EDITOR=OFF -DAIVERSE_BUILD_TOOLS=OFF
        -DAIVERSE_BUILD_TESTS=OFF -DAIVERSE_BUILD_HEADLESS=OFF)
[ -f "$OUT/static/build.ninja" ] || emcmake cmake -S "$ROOT" -B "$OUT/static" "${COMMON[@]}"
[ -f "$OUT/dynamic/build.ninja" ] || emcmake cmake -S "$ROOT" -B "$OUT/dynamic" "${COMMON[@]}" \
    -DCMAKE_C_FLAGS=-fPIC -DCMAKE_CXX_FLAGS=-fPIC -DCMAKE_EXE_LINKER_FLAGS=-sMAIN_MODULE=1
cmake --build "$OUT/static" -j "$JOBS" --target aiverse_client
# -sMAIN_MODULE=1 links every archive whole, so an archive CMake repeats on the link line for ordering
# (libaiverse_render2d.a) defines its symbols twice. Build the objects, then link once with repeats removed.
cmake --build "$OUT/dynamic" -j "$JOBS" --target aiverse_speech
cmake --build "$OUT/dynamic" -j "$JOBS" --target aiverse_client || true
( cd "$OUT/dynamic" && ninja -t commands aiverse_client | tail -1 | python3 -c '
import sys
out = []
for part in sys.stdin.read().strip().split(" && "):
    if "em++" in part:
        seen, kept = set(), []
        for tok in part.split(" "):
            if tok.endswith(".a"):
                if tok in seen: continue
                seen.add(tok)
            kept.append(tok)
        part = " ".join(kept)
    out.append(part)
print(" && ".join(out))' > relink.sh && bash relink.sh )

# 1. code:<id> swap through dlopen of a side module
P="$OUT/hot"; mkdir -p "$P"; D="$OUT/dynamic"
TEMPLATES="$(sed -n 's/^AIVERSE_TEMPLATES_DIR:[A-Z]*=//p' "$D/CMakeCache.txt" || true)"
[ -n "$TEMPLATES" ] || TEMPLATES="$HOME/.aiverse/packages/templates"
F=(-DAIVERSE_TEMPLATES_DIR="\"$TEMPLATES\"" -I"$D/gen" -I"$ROOT" -I"$ROOT/engine/game" -I"$ROOT/third_party/lua"
   -fPIC -g -std=c++20 -fno-fast-math)
sed -e 's/#elif !defined(__EMSCRIPTEN__)/#else/' -e 's/#if defined(__EMSCRIPTEN__) || defined(__ANDROID__)/#if defined(__ANDROID__)/' \
    "$ROOT/engine/game/NativeHotReload.cpp" > "$P/NativeHotReloadWeb.cpp"
em++ "${F[@]}" -DAIVERSE_NATIVE_HOT=1 -fvisibility=hidden -sSIDE_MODULE=1 \
    "$ROOT/tests/livepatch/generated/v2/PulseModule.cpp" -o "$P/pulse.wasm"
em++ "${F[@]}" -c "$P/NativeHotReloadWeb.cpp" -o "$P/hot.o"
em++ "${F[@]}" -DAIVERSE_PULSE_V2_LIB="\"$P/pulse.wasm\"" -c "$ROOT/tests/livepatch/native_hot.cpp" -o "$P/test.o"
em++ "${F[@]}" -c "$ROOT/tests/livepatch/generated/PulseModule.cpp" -o "$P/pulse_static.o"
LIBS=(libaiverse_game.a engine/actor/libaiverse_actor.a engine/actor/libaiverse_world.a libaiverse_vehicles.a
      libaiverse_roads.a libaiverse_net.a libaiverse_pack.a libaiverse_crypto.a libaiverse_zstd_dec.a libaiverse_audio.a
      libaiverse_speech.a libaiverse_lua.a libaiverse_engine.a libaiverse_native_registry.a)
( cd "$D" && em++ -g -sMAIN_MODULE=1 -sNODERAWFS=1 -sFETCH=1 -lwebsocket.js -sALLOW_MEMORY_GROWTH=1 -sSTACK_SIZE=8MB \
    "$P/test.o" "$P/pulse_static.o" "$P/hot.o" -Wl,--start-group "${LIBS[@]}" -Wl,--end-group -o "$P/hot_test.js" )
( cd "$P" && node hot_test.js )

# 2. sizes
STRIP="$(dirname "$(command -v em++)")/../bin/llvm-strip"
[ -x "$STRIP" ] || STRIP="$(command -v llvm-strip || true)"
size() { stat -c %s "$1" 2>/dev/null || stat -f %z "$1"; }
for flavour in static dynamic; do
    w="$OUT/$flavour/index.wasm"
    stripped="n/a"
    if [ -n "$STRIP" ]; then "$STRIP" --strip-all "$w" -o "$OUT/$flavour-stripped.wasm" && stripped=$(size "$OUT/$flavour-stripped.wasm"); fi
    echo "SIDE MODULE PROBE $flavour index.wasm raw=$(size "$w") stripped=$stripped index.js=$(size "$OUT/$flavour/index.js")"
done
echo "SIDE MODULE PROBE pulse.wasm $(size "$P/pulse.wasm")"
