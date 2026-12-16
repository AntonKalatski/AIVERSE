#!/usr/bin/env bash
# REEL web encode probe: builds tests/video/web/encode_probe.cpp with Emscripten (ClipRecorder + WebCodecs H.264/AAC
# encoders), records a clip in headless Chromium and checks it with ffprobe/ffmpeg: H.264 + AAC in MP4, 60 pictures,
# 2 s, pictures close to what was handed over (PSNR), the white flash and the click at the same time.
# Needs emsdk (em++), ffmpeg, node and Playwright; exit 77 (skip) without them.
#   tests/video/web/encode_probe.sh [out-dir]
# REEL_PROBE_SLOW_SUPPORT=1 keeps the AAC support question unanswered (run-time fallback to PCM).
# REEL_PROBE_FLAGS=-DREEL_PROBE_REPLAY=1 records an instant replay (kept in memory, saved after the last picture).
# REEL_PROBE_FLAGS=-DREEL_PROBE_WAIT=1 starts recording before the browser's support answer (run-time fallback path).
# REEL_PROBE_FLAGS=-DREEL_PROBE_RESTART=1 records a picture-only clip through ClipCapture and starts a second one while
# the first is still finishing: the start must be refused and the first file completed.
set -euo pipefail
root="$(cd "$(dirname "$0")/../../.." && pwd)"
out="${1:-${TMPDIR:-/tmp}/reel-web-encode}"
for tool in em++ ffmpeg ffprobe node python3; do command -v "$tool" >/dev/null || { echo "skip: $tool not found"; exit 77; }; done
mkdir -p "$out"
cd "$out"
rm -f web.mp4 web.mov ref.rgba
v="$root/engine/video"
em++ -std=c++20 -O1 -I"$root" -DAIVERSE_VIDEO_WEB=1 "$root/tests/video/web/encode_probe.cpp" "$v/web/VideoCodecWeb.cpp" "$v/web/VideoEncoderWeb.cpp" \
    "$v/VideoCodec.cpp" "$v/CodecConfig.cpp" "$v/Mp4.cpp" "$v/ClipRecorder.cpp" -sALLOW_MEMORY_GROWTH -sEXPORTED_RUNTIME_METHODS=FS \
    -sFORCE_FILESYSTEM ${REEL_PROBE_FLAGS:-} -o index.html
NODE_PATH="${NODE_PATH:-$(npm root -g)}" REEL_PROBE_DIR="$out" node "$root/tests/video/web/encode_probe.cjs"
# A browser without an AAC encoder (Chromium builds without proprietary codecs) records the sound as PCM in .mov.
if [ -f web.mp4 ]; then clip=web.mp4; audio=aac; else clip=web.mov; audio=pcm_s16le; fi
case "${REEL_PROBE_FLAGS:-}" in *REEL_PROBE_RESTART=1*) audio=none ;; esac
python3 -B "$root/tests/video/web/encode_check.py" "$out/$clip" "$out/ref.rgba" 320 180 30 "$audio"
