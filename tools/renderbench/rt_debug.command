#!/bin/bash
# Ray tracing debug view on a Mac (Metal) or Linux (Vulkan): builds aiverse_renderbench on the build volume
# (macOS) and renders a scene with the TLAS debug views (ray query per pixel).
#   tools/renderbench/rt_debug.command                     built-in smoke scene (sculpt.glb), all views
#   tools/renderbench/rt_debug.command <scene.json>        any renderbench scene, all views
#   tools/renderbench/rt_debug.command <scene.json> mask   one view: instance|distance|mask|primitive|off|reflection
#   RT_CAMERA=3 RT_PROFILE=full tools/renderbench/rt_debug.command <scene.json> reflection
#                                                          reflection = every reflected pixel in the colour of the
#                                                          TLAS row its ray hit (scene's rayTracedReflections effect,
#                                                          mode RT_MODE, default full). The report lists every TLAS
#                                                          instance (rayTracing.instanceList: row, debugColor, origin,
#                                                          model, node, mesh, material, bounds); rt_debug_identify.py
#                                                          names the instance under a pixel of the capture.
#   RT_PREVIEW=20 tools/renderbench/rt_debug.command <scene.json> instance   live window for 20 s (camera 0)
# Linux: run under a display (xvfb-run -a ...), Vulkan with VK_KHR_ray_query (lavapipe works).
# Views: instance = colour per TLAS instance (userId), distance = hit distance, mask = opaque (grey) /
# alpha-tested (green) / transparent (blue), primitive = colour per triangle. Miss = dark blue.
# Captures + report go to $OUT/captures (printed at the end). Same switches in any app:
# AIVERSE_RT_DEBUG=<view> (or AIVERSE_RT_SCENE=1 for the scene only); scene key
# "rayTracing": {"scene": true, "debugView": "instance"}.
set -u
SRC="$(cd "$(dirname "$0")/../.." && pwd)"
SCENE_IN="${1:-}"
VIEWS="${2:-all}"
[ "$VIEWS" = all ] && VIEWS="off instance distance mask primitive"

if [ "$(uname)" = Darwin ]; then
  K=""
  . "$SRC/tools/env/build_volume.sh"   # BUILD_VOLUME, ~/.config/aiverse/build-volume or the only mounted volume with AIVERSE-builds/
  v="$(aiverse_build_volume || true)"
  if [ -n "$v" ] && [ -d "$v" ] && [ -w "$v" ]; then K="$v"; fi
  if [ -z "$K" ]; then echo "The build volume is not mounted or not writable (set BUILD_VOLUME) - stopping (no internal-disk fallback)."; exit 1; fi
  OUT="$K/AIVERSE-builds/rt-accel"
else
  OUT="${RT_OUT:-$SRC/build/rt-accel}"
  export AIVERSE_GFX="${AIVERSE_GFX:-vulkan}"
fi
# Apple silicon: build arm64 even when cmake/the shell run under Rosetta (an Intel Homebrew cmake in
# /usr/local otherwise produces x86_64 binaries: slow builds, slow CPU work such as STRATA cooks).
ARCH=(); ARCH_SUFFIX=""
if [ "$(uname)" = Darwin ] && [ "$(sysctl -n hw.optional.arm64 2>/dev/null)" = 1 ]; then
  ARCH=(-DCMAKE_OSX_ARCHITECTURES=arm64); ARCH_SUFFIX="-arm64"
fi
BUILD="${RT_BUILD:-$OUT/renderbench-release$ARCH_SUFFIX}"   # RT_BUILD: reuse an existing build tree
CAP="$OUT/captures"
mkdir -p "$OUT/tmp" "$CAP"
export TMPDIR="$OUT/tmp"
echo "=== $(date) source $(git -C "$SRC" rev-parse --short HEAD) views: $VIEWS"

# Ninja when installed (also Homebrew's, often not in PATH of a .command); an existing tree keeps
# its generator. Builds run on every core (plain `cmake --build` with Make is serial).
NINJA="$(command -v ninja 2>/dev/null || ls /opt/homebrew/bin/ninja /usr/local/bin/ninja 2>/dev/null | head -1)"
GEN=(); [ -n "$NINJA" ] && GEN=(-G Ninja -DCMAKE_MAKE_PROGRAM="$NINJA")
if [ ! -f "$BUILD/CMakeCache.txt" ]; then
  cmake -S "$SRC" -B "$BUILD" ${GEN[@]+"${GEN[@]}"} ${ARCH[@]+"${ARCH[@]}"} -DCMAKE_BUILD_TYPE=Release -DAIVERSE_BUILD_RENDERBENCH=ON \
    -DAIVERSE_BUILD_TESTS=ON || exit 1
fi
cmake --build "$BUILD" --config Release --target aiverse_renderbench --parallel || exit 1
# The test target exists only where glslang/Vulkan tests are configured (not on a plain macOS build).
cmake --build "$BUILD" --config Release --target aiverse_rt_scene_contract_tests --parallel >/dev/null 2>&1 || echo "(aiverse_rt_scene_contract_tests not built here - skipped)"
BENCH="$BUILD/aiverse_renderbench"; [ -x "$BENCH" ] || BENCH="$BUILD/Release/aiverse_renderbench"
"$BUILD/aiverse_rt_scene_contract_tests" 2>/dev/null | tail -1 || true

if [ -z "$SCENE_IN" ]; then   # built-in smoke scene: one model, one camera
  mkdir -p "$OUT/scene"
  cp "$SRC/demos/model-triplanar/models/sculpt.glb" "$OUT/scene/sculpt.glb"
  cat > "$OUT/scene/scene.json" <<'JSON'
{"id": "rt-debug-smoke", "model": "sculpt.glb", "width": 960, "height": 540, "fovYDegrees": 60,
 "near": 0.05, "far": 50, "sunDirection": [0.35, 1, 0.55], "sunColor": [1, 1, 1], "sunIntensity": 3,
 "skyColor": [0.45, 0.5, 0.6], "groundColor": [0.25, 0.23, 0.2],
 "cameras": [{"name": "front", "eye": [0, 0.5, 3], "target": [0, 0.3, 0]}],
 "rayTracing": {"scene": true, "debugView": "instance"}}
JSON
  SCENE_IN="$OUT/scene/scene.json"
fi

status=0
for view in $VIEWS; do
  if [ -n "${RT_PREVIEW:-}" ]; then
    AIVERSE_BENCH_QUICK=1 "$BENCH" --scene "$SCENE_IN" --camera 0 --preview-seconds "$RT_PREVIEW" \
      --rt-scene 1 --rt-debug "$view" --warmup 5 --samples 1 --output "$CAP/rt-$view.json" || status=1
  else
    EXTRA=()
    [ -n "${RT_PROFILE:-}" ] && EXTRA+=(--profile "$RT_PROFILE")
    [ "$view" = reflection ] && EXTRA+=(--rt-reflections "${RT_MODE:-full}")
    AIVERSE_BENCH_QUICK=1 "$BENCH" --scene "$SCENE_IN" --camera "${RT_CAMERA:-0}" --rt-scene 1 --rt-debug "$view" \
      ${EXTRA[@]+"${EXTRA[@]}"} --warmup 10 --samples 3 --output "$CAP/rt-$view.json" --capture "$CAP/rt-$view.ppm" || status=1
    if command -v sips >/dev/null 2>&1 && [ -f "$CAP/rt-$view.ppm" ]; then
      sips -s format png "$CAP/rt-$view.ppm" --out "$CAP/rt-$view.png" >/dev/null 2>&1 || true
    fi
  fi
  python3 - "$CAP/rt-$view.json" <<'PY' || status=1
import json, sys
r = json.load(open(sys.argv[1]))
rt = r.get("rayTracing", {})
print(sys.argv[1].rsplit("/", 1)[-1], "complete:", r.get("complete"), r.get("error") or "",
      "| device RT:", rt.get("deviceSupported"), "hardware:", rt.get("deviceHardware"),
      "| enabled:", rt.get("enabled"), "view:", rt.get("debugView"),
      "| instances:", rt.get("instances"), "BLAS:", rt.get("blasCached"), "failed:", rt.get("blasFailed"),
      "TLAS builds/refits/unchanged:", rt.get("tlasBuilds"), rt.get("tlasRefits"), rt.get("tlasUnchanged"))
lst = rt.get("instanceList", [])
print(f"    TLAS instances listed: {len(lst)} (rayTracing.instanceList); by origin:",
      {o: sum(1 for i in lst if i.get("origin") == o) for o in sorted({i.get("origin") for i in lst})})
sys.exit(0 if r.get("complete") and (rt.get("enabled") or rt.get("instances")) else 1)
PY
done
echo "captures and reports: $CAP"
exit $status
