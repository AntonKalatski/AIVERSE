#!/usr/bin/env bash
# REEL web decode probe: makes an H.264 clip and its RGBA reference with ffmpeg (libx264, B-frames, tagged BT.709), builds
# tests/video/web/decode_probe.cpp with Emscripten (clip embedded) and plays it in headless Chromium through the
# WebCodecs backend. Needs emsdk (em++), ffmpeg with libx264, node and Playwright; exit 77 (skip) without them.
#   tests/video/web/decode_probe.sh [out-dir]
set -euo pipefail
root="$(cd "$(dirname "$0")/../../.." && pwd)"
out="${1:-${TMPDIR:-/tmp}/reel-web-decode}"
for tool in em++ ffmpeg node; do command -v "$tool" >/dev/null || { echo "skip: $tool not found"; exit 77; }; done
encoders="$(ffmpeg -hide_banner -encoders 2>/dev/null || true)"
[[ "$encoders" == *libx264* ]] || { echo "skip: ffmpeg without libx264"; exit 77; }
mkdir -p "$out"
cd "$out"
ffmpeg -loglevel error -y -f lavfi -i testsrc2=size=320x180:rate=30 -frames:v 45 -c:v libx264 -profile:v high -bf 2 -g 15 -pix_fmt yuv420p -colorspace bt709 -color_primaries bt709 -color_trc bt709 clip.mp4
ffmpeg -loglevel error -y -i clip.mp4 -vf scale=in_color_matrix=bt709 -f rawvideo -pix_fmt rgba ref.rgba
v="$root/engine/video"
em++ -std=c++20 -O1 -I"$root" -DAIVERSE_VIDEO_WEB=1 "$root/tests/video/web/decode_probe.cpp" "$v/web/VideoCodecWeb.cpp" "$v/VideoCodec.cpp" \
    "$v/CodecConfig.cpp" "$v/Mp4.cpp" "$v/VideoFrameReader.cpp" -sALLOW_MEMORY_GROWTH --embed-file clip.mp4@/clip.mp4 \
    --embed-file ref.rgba@/ref.rgba -o index.html
NODE_PATH="${NODE_PATH:-$(npm root -g)}" REEL_PROBE_DIR="$out" node "$root/tests/video/web/decode_probe.cjs"
