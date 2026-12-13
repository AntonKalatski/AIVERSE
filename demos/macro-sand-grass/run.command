#!/bin/bash
# Keep all generated data/builds/captures on the external volume.
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
SRC="$(cd "$HERE/../.." && pwd)"
MODE="${1:-review}"
case "$MODE" in assets|review|tree|crown|ground-shadow|sediment|backlight|transmission|distance|tour|stills|shadows|all) ;; *) echo "usage: bash $0 [assets|review|tree|crown|ground-shadow|sediment|backlight|transmission|distance|tour|stills|shadows|all]"; exit 2;; esac
K=""
. "$SRC/tools/env/build_volume.sh"   # BUILD_VOLUME, ~/.config/aiverse/build-volume or the only mounted volume with AIVERSE-builds/
v="$(aiverse_build_volume || true)"
if [ -n "$v" ] && [ -d "$v" ] && [ -w "$v" ]; then K="$v"; fi
if [ -z "$K" ]; then echo "The build volume is not mounted/writable (set BUILD_VOLUME); no internal-disk fallback"; exit 1; fi
OUT="$K/AIVERSE-builds/macro-sand-grass"
BUILD="$OUT/renderbench-release"
SPECIES="${2:-apple}"
SEASON="${3:-summer}"
case "$SEASON" in spring|summer|autumn|winter) ;; *) echo "Invalid season: $SEASON" >&2; exit 2;; esac
if [[ ! "$SPECIES" =~ ^[a-z]+$ ]]; then echo "Invalid tree preset: $SPECIES" >&2; exit 2; fi
SCENE="$OUT/scene"
if [ "$SPECIES" != apple ]; then SCENE="$OUT/trees/$SPECIES"; fi
if [ "$SEASON" != summer ]; then SCENE="$OUT/trees/$SPECIES/$SEASON"; fi
CAP="$OUT/captures"
mkdir -p "$OUT/tmp" "$SCENE" "$CAP"
export TMPDIR="$OUT/tmp"
exec > >(tee -a "$OUT/run.log") 2>&1
# Reuse the isolated environment created for the first demo launch.
DEFAULT_PYTHON="python3"
[ ! -x "$K/AIVERSE-builds/macro-python/bin/python" ] || DEFAULT_PYTHON="$K/AIVERSE-builds/macro-python/bin/python"
PYTHON="${AIVERSE_PYTHON:-$DEFAULT_PYTHON}"
"$PYTHON" -c 'import numpy, PIL' || { echo "Install numpy and Pillow in your Python environment, or set AIVERSE_PYTHON"; exit 1; }
echo "=== $(date) source $(git -C "$SRC" rev-parse --short HEAD) mode $MODE"
"$PYTHON" "$SRC/tools/renderbench/macro_sand_grass.py" "$SCENE" --tree "$SPECIES" --season "$SEASON"
"$PYTHON" "$SRC/tools/renderbench/verify_macro_sand_grass.py" "$SCENE"
if [ "$MODE" = assets ]; then exit 0; fi
if [ -n "${AIVERSE_RENDERBENCH:-}" ]; then
  BIN="$AIVERSE_RENDERBENCH"
else
  cmake -S "$SRC" -B "$BUILD" -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_ARCHITECTURES=arm64 -DAIVERSE_BUILD_RENDERBENCH=ON
  cmake --build "$BUILD" --config Release --target aiverse_renderbench --parallel "${AIVERSE_JOBS:-8}"
  BIN="$BUILD/aiverse_renderbench"
  [ -x "$BIN" ] || BIN="$BUILD/Release/aiverse_renderbench"
fi
[ -x "$BIN" ] || { echo "renderbench binary missing: $BIN"; exit 1; }
# Use native HDR forward PBR with LumaWeave indirect probes.
# Direct LUMA MRT, SSR and reflection probes remain separate incompatible routes.
export AIVERSE_MODEL_SSR=0 AIVERSE_REFLECTION_PROBES=0
export AIVERSE_PRISMA_TEMPORAL=1 AIVERSE_PRISMA_JITTER=1 AIVERSE_PRISMA_AUTO_EXPOSURE=1
export AIVERSE_PRISMA_UPSCALE=0 AIVERSE_PRISMA_ADAPTIVE=0
# Mixed-scene metadata replay remains independently gated; thin sheets use the canonical fallback.
export AIVERSE_MACRO_TEMPORAL_RECEIVERS=0 AIVERSE_MACRO_LOCAL_TILES=0
if [ "$MODE" = stills ] || [ "$MODE" = all ]; then
  for ((i=0;i<8;i++)); do
    for m in auto off; do
      recipe="$SCENE/scene.json"
      [ "$m" = auto ] || recipe="$SCENE/scene-off.json"
      stem="$CAP/$(printf '%02d' "$i")-$m"
      echo "--- camera $i $m"
      "$BIN" --scene "$recipe" --profile hdr --camera "$i" --warmup 120 --samples 30 --freeze-time 0 \
        --output "$stem.json" --capture "$stem.ppm"
      sips -s format png "$stem.ppm" --out "$stem.png" >/dev/null
    done
  done
  "$PYTHON" "$SRC/tools/renderbench/verify_macro_sand_grass.py" "$SCENE" --captures "$CAP"
fi
if [ "$MODE" = shadows ] || [ "$MODE" = all ]; then
  SHADOW_CAP="$OUT/shadow-captures"
  mkdir -p "$SHADOW_CAP"
  for ((i=0;i<2;i++)); do
    for m in 1 0; do
      stem="$SHADOW_CAP/$(printf '%02d' "$i")-$m"
      echo "--- shadow camera $i sampling=$m"
      AIVERSE_SHADOW_SAMPLE="$m" "$BIN" --scene "$SCENE/scene-shadows.json" --profile hdr \
        --camera "$i" --warmup 60 --samples 30 --freeze-time 0 \
        --output "$stem.json" --capture "$stem.ppm"
      sips -s format png "$stem.ppm" --out "$stem.png" >/dev/null
    done
  done
  for variant in relief ordinary; do
    for i in 0 1; do
      for sample in 1 0; do
        stem="$SHADOW_CAP/leaf-$variant-$i-$sample"
        AIVERSE_SHADOW_SAMPLE="$sample" AIVERSE_PRISMA_AUTO_EXPOSURE=0 AIVERSE_PRISMA_TEMPORAL=0 \
          "$BIN" --scene "$SCENE/scene-close-shadows-$variant.json" --profile hdr --camera "$i" \
          --warmup 8 --samples 30 --freeze-time 0 --output "$stem.json" --capture "$stem.ppm"
      done
    done
  done
  "$PYTHON" "$SRC/tools/renderbench/verify_macro_sand_grass.py" "$SCENE" --shadow-captures "$SHADOW_CAP"
fi
if [ "$MODE" = transmission ] || [ "$MODE" = all ]; then
  SSS_CAP="$OUT/transmission-captures"
  mkdir -p "$SSS_CAP"
  for side in on off; do
    AIVERSE_PRISMA_AUTO_EXPOSURE=0 AIVERSE_PRISMA_TEMPORAL=0 "$BIN" \
      --scene "$SCENE/scene-backlight-$side.json" --profile hdr --camera 0 \
      --warmup 35 --samples 30 --freeze-time 0 --output "$SSS_CAP/$side.json" --capture "$SSS_CAP/$side.ppm"
  done
  AIVERSE_SHADOW_SAMPLE=0 AIVERSE_PRISMA_AUTO_EXPOSURE=0 AIVERSE_PRISMA_TEMPORAL=0 "$BIN" \
    --scene "$SCENE/scene-backlight-on.json" --profile hdr --camera 0 \
    --warmup 35 --samples 30 --freeze-time 0 --output "$SSS_CAP/unshadowed.json" --capture "$SSS_CAP/unshadowed.ppm"
  "$PYTHON" "$SRC/tools/renderbench/verify_macro_sand_grass.py" "$SCENE" --transmission-captures "$SSS_CAP"
fi
if [ "$MODE" = distance ] || [ "$MODE" = all ]; then
  DIST="$OUT/distance-captures"
  mkdir -p "$DIST"
  index=0
  for metres in 0.008 0.18 0.6 1.5 4.0 10.0 25.0 120.0; do
    "$BIN" --scene "$SCENE/scene-distance.json" --profile hdr --camera "$index" --macro-review \
      --preview-seconds 1.15 --warmup 15 --samples 30 --output "$DIST/trail_${metres}m.json"
    index=$((index+1))
  done
  "$PYTHON" "$SRC/tools/renderbench/verify_macro_sand_grass.py" "$SCENE" --distance-captures "$DIST"
fi
if [ "$MODE" = crown ]; then
  "$BIN" --scene "$SCENE/scene-crown-review.json" --profile hdr --macro-review --camera 0 --warmup 60 --samples 30 --output "$SCENE/crown-review-result.json"
fi
if [ "$MODE" = tree ]; then
  "$BIN" --scene "$SCENE/scene-tree-review.json" --profile hdr --macro-review --camera 0 --warmup 60 --samples 30 --output "$SCENE/tree-review-result.json"
fi
if [ "$MODE" = ground-shadow ]; then
  "$BIN" --scene "$SCENE/scene-ground-shadow-review.json" --profile hdr --macro-review --camera 0 --warmup 60 --samples 30 --output "$OUT/ground-shadow.json"
fi
if [ "$MODE" = sediment ]; then
  "$BIN" --scene "$SCENE/scene-sediment-review.json" --profile hdr --macro-review --camera 0 --warmup 60 --samples 30 --output "$OUT/sediment.json"
fi
if [ "$MODE" = backlight ]; then
  "$BIN" --scene "$SCENE/scene.json" --profile hdr --macro-review --camera 7 --warmup 60 --samples 30 --output "$OUT/backlight.json"
fi
if [ "$MODE" = tour ]; then
  "$BIN" --scene "$SCENE/scene.json" --profile hdr --tour "$SCENE/tour.json" --warmup 120 --samples 30 --output "$OUT/tour.json"
fi
if [ "$MODE" = review ] || [ "$MODE" = all ]; then
  "$BIN" --scene "$SCENE/scene.json" --profile hdr --macro-review --warmup 60 --samples 30 --output "$OUT/review.json"
fi
echo "MACRO demo output: $OUT"
