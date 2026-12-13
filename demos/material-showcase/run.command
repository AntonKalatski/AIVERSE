#!/bin/bash
# AIVERSE material showcase: build aiverse_renderbench on the build volume (once), render every camera
# of demos/material-showcase/scene with Metal, then play the camera tour in a window.
#   ./run.command            build if needed, capture stills, play the tour
#   ./run.command stills     only the stills
#   ./run.command tour       only the tour window
set -u
HERE="$(cd "$(dirname "$0")" && pwd)"
SRC="$(cd "$HERE/../.." && pwd)"
SCENE="$HERE/scene"
MODE="${1:-all}"
[ $# -eq 0 ] && [ -f "$HERE/.mode" ] && MODE="$(cat "$HERE/.mode")"

K=""
. "$SRC/tools/env/build_volume.sh"   # BUILD_VOLUME, ~/.config/aiverse/build-volume or the only mounted volume with AIVERSE-builds/
v="$(aiverse_build_volume || true)"
if [ -n "$v" ] && [ -d "$v" ] && [ -w "$v" ]; then K="$v"; fi
if [ -z "$K" ]; then echo "The build volume is not mounted or not writable (set BUILD_VOLUME) - stopping (no internal-disk fallback)."; read -r -p "Enter to close"; exit 1; fi
OUT="$K/AIVERSE-builds/material-showcase"
BUILD="$OUT/renderbench-release"
CAP="$OUT/captures"
mkdir -p "$OUT" "$CAP" "$OUT/tmp"
export TMPDIR="$OUT/tmp"
LOG="$OUT/run.log"
exec > >(tee -a "$LOG" "$HERE/run.log") 2>&1
if [ "$(git -C "$SRC" config --get core.sparseCheckout)" = true ]; then echo "--- full checkout of the worktree"; git -C "$SRC" sparse-checkout disable || exit 1; fi
echo "=== $(date) source $(git -C "$SRC" rev-parse --short HEAD) mode $MODE"

if [ ! -f "$SCENE/scene.json" ]; then echo "--- generating the scene"; python3 "$SRC/tools/renderbench/material_showcase.py" "$SCENE" || { echo "needs python3 with numpy and Pillow"; exit 1; }; fi
BIN="${AIVERSE_RENDERBENCH:-$BUILD/aiverse_renderbench}"
if [ ! -x "$BIN" ]; then
  echo "--- building aiverse_renderbench in $BUILD"
  GEN=(); command -v ninja >/dev/null && GEN=(-G Ninja)
  LAUNCH=(); command -v ccache >/dev/null && LAUNCH=(-DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache) && export CCACHE_DIR="$K/AIVERSE-builds/.ccache"
  cmake -S "$SRC" -B "$BUILD" ${GEN[@]+"${GEN[@]}"} -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_ARCHITECTURES=arm64 -DAIVERSE_BUILD_RENDERBENCH=ON ${LAUNCH[@]+"${LAUNCH[@]}"} || { echo "CONFIGURE FAILED"; read -r -p "Enter"; exit 1; }
  cmake --build "$BUILD" --target aiverse_renderbench -j "$(sysctl -n hw.ncpu)" || { echo "BUILD FAILED"; read -r -p "Enter"; exit 1; }
  BIN="$(find "$BUILD" -name aiverse_renderbench -type f -perm -111 | head -1)"
fi
echo "binary: $BIN"

if [ "$MODE" = all ] || [ "$MODE" = stills ]; then
  n=$(python3 -c "import json,sys;print(len(json.load(open(sys.argv[1]))['cameras']))" "$SCENE/scene.json")
  for ((i=0;i<n;i++)); do
    echo "--- camera $i"
    AIVERSE_BENCH_QUICK=1 "$BIN" --scene "$SCENE/scene.json" --profile full --camera "$i" --warmup 240 --samples 30 \
      --output "$CAP/camera-$i.json" --capture "$CAP/camera-$i.ppm"
    echo "exit $? camera $i"
  done
  mkdir -p "$HERE/captures"
  for f in "$CAP"/camera-*.ppm; do sips -s format png "$f" --out "$HERE/captures/$(basename "${f%.ppm}").png" >/dev/null 2>&1 || cp "$f" "$HERE/captures/"; done
  cp "$CAP"/camera-*.json "$HERE/captures/" 2>/dev/null
  echo "STILLS DONE -> $HERE/captures"
fi

if [ "$MODE" = all ] || [ "$MODE" = tour ]; then
  echo "--- tour"
  AIVERSE_BENCH_QUICK=1 "$BIN" --scene "$SCENE/scene.json" --profile full --tour "$SCENE/tour.json" --warmup 120 --samples 30 \
    --output "$CAP/tour.json"
  echo "exit $? tour"
fi
echo "=== finished $(date)"
