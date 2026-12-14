#!/usr/bin/env bash
# REEL web camera probe: builds tests/video/web/camera_probe.cpp with Emscripten and runs it in headless Chromium
# with Chromium's fake camera (--use-fake-device-for-media-stream). Needs emsdk (em++ on PATH), node and
# Playwright. Exit 77 (skip) without them.
#   tests/video/web/camera_probe.sh [out-dir]
set -euo pipefail
root="$(cd "$(dirname "$0")/../../.." && pwd)"
out="${1:-${TMPDIR:-/tmp}/reel-web-camera}"
command -v em++ >/dev/null || { echo "skip: em++ not found"; exit 77; }
command -v node >/dev/null || { echo "skip: node not found"; exit 77; }
mkdir -p "$out"
v="$root/engine/video"
em++ -std=c++20 -O1 -I"$root" "$root/tests/video/web/camera_probe.cpp" "$v/web/CameraWeb.cpp" "$v/CameraCapture.cpp" "$v/VideoCodec.cpp" \
    "$v/CodecConfig.cpp" "$v/Mp4.cpp" "$v/VideoFrameReader.cpp" "$v/VideoPlayer.cpp" -sALLOW_MEMORY_GROWTH -o "$out/index.html"
cd "$out"
NODE_PATH="${NODE_PATH:-$(npm root -g)}" REEL_PROBE_DIR="$out" node "$root/tests/video/web/camera_probe.cjs"
