#!/usr/bin/env bash
# Link the XR room against an Emscripten client build made with AIVERSE_WEB_XR=ON
# (emcmake cmake -DAIVERSE_WEB_XR=ON ...; ninja aiverse_client). Usage: build.sh <web-build> <output>
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd)
demo="$root/demos/xr-room"
build=$(cd "${1:?Pass the Emscripten CMake build directory}" && pwd)
mkdir -p "${2:?Pass the output directory}"
out=$(cd "$2" && pwd)
cd "$build"
rsp=CMakeFiles/aiverse_client.dir
inc=()
if [ -f "$rsp/includes_CXX.rsp" ]; then inc=(@"$rsp/includes_CXX.rsp"); else
  read -r -a inc < <(grep "INCLUDES = " build.ninja | tr ' ' '\n' | grep -E "^-I|^-isystem" | sort -u | tr '\n' ' ') || true
fi
libs=()
if [ -f "$rsp/linkLibs.rsp" ]; then libs=(@"$rsp/linkLibs.rsp"); else
  # Ninja keeps no response files: take the client's LINK_LIBRARIES from build.ninja.
  read -r -a libs < <(awk '/^build index\.html: CXX_EXECUTABLE_LINKER__aiverse_client/{f=1;next} f&&/LINK_LIBRARIES =/{sub(/.*LINK_LIBRARIES = /,"");print;exit}' build.ninja)
fi
em++ -std=c++20 -O2 -DNDEBUG -DRMLUI_STATIC_LIB -DAIVERSE_WEB_XR=1 -I"$root" -I"$root/libraries/include" "${inc[@]}" \
    "$demo/main.cpp" -Wl,--start-group "${libs[@]}" -Wl,--end-group -o "$out/index.js" \
    --preload-file="$root/engine/assets/fonts/ui.ttf@/xr/ui.ttf" \
    --preload-file="$root/engine/assets/ui@/xr/ui" \
    --pre-js "$root/engine/platform/web/webxr.js" \
    -sUSE_WEBGL2=1 -sMAX_WEBGL_VERSION=2 -sMIN_WEBGL_VERSION=2 -sALLOW_MEMORY_GROWTH=1 \
    -sEXPORTED_FUNCTIONS=_main,_malloc,_free,_xr_room_enter,_xr_room_supported,_xr_room_frame,_xr_room_held,_xr_room_clicks,_xr_room_pings,_xr_room_ar_preview \
    -lidbfs.js -sFETCH=1 -lwebsocket.js
if [ -f "$root/tools/site/web_demos.py" ]; then python3 -B "$root/tools/site/web_demos.py" --loader "$out/index.js"; fi
# This Emscripten names the preload run dependency after the output path: keep only the file name.
python3 - "$out/index.js" "$out/index.data" <<'PY'
import sys
p, full = sys.argv[1], sys.argv[2]
s = open(p, encoding="utf-8").read().replace(full, "index.data")
open(p, "w", encoding="utf-8").write(s)
PY
cp "$demo/index.html" "$out/index.html"
