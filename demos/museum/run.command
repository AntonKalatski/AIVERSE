#!/bin/bash
# AIVERSE museum: build renderbench (+ walking) and the TerraWeave exporter on the build volume, export the
# atrium tree and grass, render every camera with Metal, then open the museum to walk around.
#   ./run.command          build if needed, then walk
#   ./run.command walk     only walk        ./run.command stills   only stills
#   ./run.command tour     camera tour      ./run.command video   tour rendered to an mp4
#   ./run.command prepare  light cache + Metal shaders of the scene (optional offline preparation)
#        (a .mode file next to this script overrides the default)
set -u
HERE="$(cd "$(dirname "$0")" && pwd)"
SRC="$(cd "$HERE/../.." && pwd)"
SCENE="$HERE/scene"
MODE="${1:-walk}"
[ $# -eq 0 ] && [ -f "$HERE/.mode" ] && MODE="$(cat "$HERE/.mode")"

K=""
. "$SRC/tools/env/build_volume.sh"   # BUILD_VOLUME, ~/.config/aiverse/build-volume or the only mounted volume with AIVERSE-builds/
v="$(aiverse_build_volume || true)"
if [ -n "$v" ] && [ -d "$v" ] && [ -w "$v" ]; then K="$v"; fi
if [ -z "$K" ]; then echo "The build volume is not mounted or not writable (set BUILD_VOLUME) - stopping (no internal-disk fallback)."; read -r -p "Enter to close"; exit 1; fi
OUT="$K/AIVERSE-builds/material-showcase"
BUILD="$OUT/renderbench-release"
# One build tree per source checkout: a tree configured from another worktree would "build" that other
# source and leave a stale binary here.
if [ -f "$BUILD/CMakeCache.txt" ] && ! grep -qx "CMAKE_HOME_DIRECTORY:INTERNAL=$SRC" "$BUILD/CMakeCache.txt"; then
  BUILD="$OUT/renderbench-$(basename "$SRC")"
fi
CAP="$OUT/museum-captures"
mkdir -p "$OUT" "$CAP" "$OUT/tmp"
export TMPDIR="$OUT/tmp"
# Python for the generators: the system python3 when it has numpy and Pillow, else a venv on the build volume.
PY=python3
if ! python3 -c "import numpy, PIL" >/dev/null 2>&1; then
  VENV="$OUT/pyenv"
  [ -x "$VENV/bin/python3" ] || python3 -m venv "$VENV" || { echo "python3 -m venv failed"; exit 1; }
  "$VENV/bin/python3" -c "import numpy, PIL" >/dev/null 2>&1 || "$VENV/bin/python3" -m pip install -q numpy Pillow \
    || { echo "could not install numpy and Pillow into $VENV"; exit 1; }
  PY="$VENV/bin/python3"
fi
exec > >(tee -a "$OUT/museum-run.log" "$HERE/run.log") 2>&1
if [ "$(git -C "$SRC" config --get core.sparseCheckout)" = true ]; then git -C "$SRC" sparse-checkout disable || exit 1; fi
echo "=== $(date) source $(git -C "$SRC" rev-parse --short HEAD) mode $MODE"

# Local MetaHuman exports for hall 6 (VIVID gallery; gitignored, never committed): Studio's package step
# (pinned companion source maps fetched from metahuman-to-glb, SHA-256 checked; baked into the build-volume
# build folder); the generator reads $AIVERSE_MUSEUM_METAHUMANS/index.json. Without them (or without node)
# the gallery uses VIVID's procedural humans and says so.
MH_IN="$HERE/assets-incoming/metahumans"; MH_OUT="$OUT/metahumans"
if [ -d "$MH_IN" ]; then
  "$PY" "$SRC/tools/renderbench/museum_metahumans.py" "$MH_IN" "$MH_OUT" --install-tooling --fetch-maps \
    || echo "MetaHumans not prepared: the VIVID gallery uses procedural humans"
fi
export AIVERSE_MUSEUM_METAHUMANS="$MH_OUT"
# Captured walks for the hall 6 walkers (CMU mocap, BVH; downloaded into the build-volume build folder, never
# committed). Without them the walkers use MotionWeave's generated walk.
"$PY" "$SRC/tools/renderbench/museum_mocap.py" "$OUT/mocap" || echo "mocap not prepared: generated walk"
export AIVERSE_MUSEUM_MOCAP="$OUT/mocap"
# Hall 6 weapons (Sketchfab, CC BY 4.0; gitignored, never committed). The scene carries them in scene/weapons,
# the same layout as the Windows package (museum_assets.py). Source, first complete one wins:
# $AIVERSE_MUSEUM_WEAPONS_SOURCE, this checkout's assets-incoming, any other worktree's, the build-volume copy
# of an earlier run. The build-volume copy is what scene/weapons links to, so any worktree / queue checkout finds it.
WEAPON_FILES=(fps_pistol_animations.glb t77_handgun.glb akm.glb)
has_weapons() { [ -n "$1" ] || return 1; for f in "${WEAPON_FILES[@]}"; do [ -s "$1/$f" ] || return 1; done; }
WSRC=""
while IFS= read -r c; do has_weapons "$c" && { WSRC="$c"; break; }; done < <(
  printf '%s\n' "${AIVERSE_MUSEUM_WEAPONS_SOURCE:-}" "$HERE/assets-incoming"
  git -C "$SRC" worktree list --porcelain 2>/dev/null | sed -n 's|^worktree \(.*\)$|\1/demos/museum/assets-incoming|p'
  printf '%s\n' "$OUT/weapons")
if [ -n "$WSRC" ]; then
  mkdir -p "$OUT/weapons" "$SCENE/weapons"
  for f in "${WEAPON_FILES[@]}"; do
    if [ "$WSRC" != "$OUT/weapons" ] && { [ ! -f "$OUT/weapons/$f" ] || [ "$WSRC/$f" -nt "$OUT/weapons/$f" ]; }; then
      cp -p "$WSRC/$f" "$OUT/weapons/$f" || { echo "cannot copy $f to $OUT/weapons"; exit 1; }
    fi
    ln -sfn "$OUT/weapons/$f" "$SCENE/weapons/$f"
  done
  export AIVERSE_MUSEUM_WEAPONS=weapons
  echo "range weapons: $WSRC -> scene/weapons"
else
  echo "range weapons: not found (${WEAPON_FILES[*]}; set AIVERSE_MUSEUM_WEAPONS_SOURCE): the range has no weapons"
fi

# Regenerate when the generator (or a room content module) is newer than the scene, or when the scene
# predates content streaming (no "streaming" block); scene/terra and scene/strata/cooked are kept.
NEWER=""
[ -f "$SCENE/scene.json" ] && NEWER="$(find "$SRC/tools/renderbench" \( -name 'museum_*.py' -o -path '*museum_rooms/*.py' -o -name material_showcase.py \) -newer "$SCENE/scene.json" | head -1)"
[ -f "$SCENE/scene.json" ] && ! grep -q '"streaming"' "$SCENE/scene.json" && NEWER="${NEWER:-no streaming block}"
[ -f "$SCENE/scene.json" ] && [ -f "$MH_OUT/index.json" ] && [ "$MH_OUT/index.json" -nt "$SCENE/scene.json" ] && NEWER="${NEWER:-MetaHuman packages}"
[ -f "$SCENE/scene.json" ] && [ -f "$OUT/mocap/index.json" ] && [ "$OUT/mocap/index.json" -nt "$SCENE/scene.json" ] && NEWER="${NEWER:-mocap clips}"
# weapons found now, but the scene still names the old ../assets-incoming paths: point it at scene/weapons
[ -f "$SCENE/scene.json" ] && [ -n "$WSRC" ] && ! grep -q '"weapons/akm.glb"' "$SCENE/scene.json" && NEWER="${NEWER:-range weapons}"
if [ ! -f "$SCENE/scene.json" ] || [ -n "$NEWER" ]; then
  echo "--- generating the museum ${NEWER:+(changed: $NEWER)}"
  "$PY" "$SRC/tools/renderbench/museum_showcase.py" "$SCENE" || { echo "needs python3 with numpy and Pillow"; exit 1; }
elif [ "$SRC/tools/renderbench/museum_showcase.py" -nt "$SCENE/scene.json" ]; then
  # A changed generator (materials, lights, shadow settings) must reach the scene; the STRATA cook
  # (content-checked) and the TerraWeave export are kept.
  echo "--- regenerating the museum (generator is newer than scene.json)"
  "$PY" "$SRC/tools/renderbench/museum_showcase.py" "$SCENE" || { echo "needs python3 with numpy and Pillow"; exit 1; }
fi

echo "--- building aiverse_renderbench and aiverse_terraweave_vegetation"
# Ninja when installed (Homebrew's is often not in the PATH of a .command); an existing tree keeps its
# generator. ccache / sccache are picked up by CMake itself (AIVERSE_COMPILER_CACHE).
NINJA="$(command -v ninja 2>/dev/null || ls /opt/homebrew/bin/ninja /usr/local/bin/ninja 2>/dev/null | head -1)"
GEN=(); [ -n "$NINJA" ] && [ ! -f "$BUILD/CMakeCache.txt" ] && GEN=(-G Ninja -DCMAKE_MAKE_PROGRAM="$NINJA")
# AIVERSE_ENABLE_PHYSICS: Box3D character controller for --walk (optional engine module, off by default).
# AIVERSE_BUILD_AUTOLOD: the meshoptimizer worker aiverse_lod_simplify for the LOD gallery (hall 5).
if [ ! -f "$BUILD/CMakeCache.txt" ] || ! grep -q '^AIVERSE_ENABLE_PHYSICS:BOOL=ON' "$BUILD/CMakeCache.txt" \
   || ! grep -q '^AIVERSE_BUILD_AUTOLOD:BOOL=ON' "$BUILD/CMakeCache.txt"; then
  cmake -S "$SRC" -B "$BUILD" ${GEN[@]+"${GEN[@]}"} -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_ARCHITECTURES=arm64 \
    -DAIVERSE_BUILD_RENDERBENCH=ON -DAIVERSE_ENABLE_PHYSICS=ON -DAIVERSE_BUILD_AUTOLOD=ON || { echo "CONFIGURE FAILED"; exit 1; }
fi
cmake --build "$BUILD" --target aiverse_renderbench aiverse_terraweave_vegetation aiverse_lod_simplify -j "$(sysctl -n hw.ncpu)" || { echo "BUILD FAILED"; exit 1; }
BIN="$(find "$BUILD" -name aiverse_renderbench -type f -perm -111 | head -1)"
VEG="$(find "$BUILD" -name aiverse_terraweave_vegetation -type f -perm -111 | head -1)"
echo "binaries: $BIN $VEG"
# LOD gallery: offline autoLOD chains with the engine tool (tools/models/autolod.py); without them the
# renderer's runtime autoLOD builds the chains at load.
LODW="$(find "$BUILD" -name aiverse_lod_simplify -type f -perm -111 | head -1)"
if [ -n "$LODW" ]; then
  "$PY" "$SRC/tools/renderbench/museum_rooms/lod_gallery.py" autolod "$SCENE" --worker "$LODW" || echo "autoLOD step failed: runtime autoLOD is used"
fi

if ! cmp -s "$SCENE/terra-ground.json" "$SCENE/terra/.ground.json"; then
  echo "--- TerraWeave: exporting the atrium tree and grass"
  MAT="$("$PY" "$SRC/tools/pkg/aiverse_pkg.py" fetch vegetation-pbr 2>>"$OUT/museum-run.log" | tail -1)"
  echo "vegetation-pbr: $MAT"
  EXPORT="$OUT/terra-export-$(date +%Y%m%d-%H%M%S)"
  ARGS=(--out "$EXPORT" --catalog botanical --variants 1 --seed 2718 --season summer --age-ticks 100 --mature-ticks 100 --ground "$SCENE/terra-ground.json")
  [ -d "$MAT/textures" ] && ARGS+=(--materials "$MAT/textures")
  "$VEG" "${ARGS[@]}" && mkdir -p "$SCENE/terra" && cp -R "$EXPORT/." "$SCENE/terra/" && cp "$SCENE/terra-ground.json" "$SCENE/terra/.ground.json" || echo "TerraWeave export failed: the museum opens without the tree"
fi
# Put the exported tree and grass into scene.json; walk.timeOfDay and the walk-bar font.
"$PY" "$SRC/tools/renderbench/museum_terra.py" "$SCENE" "$SRC"

# AIVERSE_STRATA_COOK_REFRESH=1: a STRATA source whose cook is missing or stale (the log says which key
# field changed) is built once on the streaming worker and its cook rewritten into scene/strata/cooked,
# so the next run reads it. Every run uses the same cook key (geometry + builder version only).
RECIPE="$SCENE/scene.json"
MACRO_PRESET="${AIVERSE_MUSEUM_MACRO:-}"
if [ -z "$MACRO_PRESET" ]; then
  case "$MODE" in
    walk|walktest|tour|prepare) MACRO_PRESET=balanced ;;
    *) MACRO_PRESET=full ;;
  esac
fi
case "$MACRO_PRESET" in
  balanced|performance)
    "$PY" "$SRC/tools/renderbench/museum_macro.py" "$RECIPE" "--$MACRO_PRESET" || exit 1
    RECIPE="$SCENE/scene-$MACRO_PRESET.json" ;;
  full) ;;
  *) echo "Unknown macro preset: $MACRO_PRESET" >&2; exit 1 ;;
esac
if [ "$MACRO_PRESET" = performance ]; then
  export AIVERSE_PRISMA_TEMPORAL=${AIVERSE_PRISMA_TEMPORAL:-1}
  export AIVERSE_PRISMA_JITTER=${AIVERSE_PRISMA_JITTER:-1}
  export AIVERSE_PRISMA_UPSCALE=${AIVERSE_PRISMA_UPSCALE:-1}
fi
run_cam() { AIVERSE_STRATA_COOK_REFRESH=1 AIVERSE_BENCH_QUICK=1 "$BIN" --scene "$RECIPE" --profile full "$@"; }
# Eye adaptation (postfx autoExposure) meters only with this flag; stills keep the fixed exposure.
# Temporal resolve without the legacy scene jitter: measured 3-5x less frame-to-frame flicker on Metal.
run_live() { AIVERSE_PRISMA_TEMPORAL=${AIVERSE_PRISMA_TEMPORAL:-1} AIVERSE_PRISMA_AUTO_EXPOSURE=1 run_cam "$@"; }
# One line per run: how STRATA's hall loaded (cooked loaded / missing / stale, rebuilt, worker and
# owner-thread times) from the renderbench report.
strata_line() {
  "$PY" - "$1" <<'PY' 2>/dev/null || true
import json, sys
r = json.load(open(sys.argv[1]))
s = (r.get("streaming") or {}).get("strata") or r.get("geometrySceneStrata")
if not s: sys.exit(0)
cells = [c for c in (r.get("streaming") or {}).get("cells", []) if c.get("strata")]
load = f" resident in {cells[0]['lastLoadMs'] / 1000:.2f} s" if cells else ""
print(f"STRATA load:{load} | cooked {s['loaded']} loaded, {s['missing']} missing, {s['stale']} stale, {s['rejected']} rejected,"
      f" {s['rebuilt']} rebuilt, {s['written']} written | worker {s['workerStageMs'] / 1000:.2f} s (read {s['cookedLoadMs'] / 1000:.2f} s,"
      f" build {s['buildMs'] / 1000:.1f} s) | owner {s['ownerLoadMs'] / 1000:.2f} s (source upload {s['sourceUploadMs'] / 1000:.2f} s,"
      f" STRATA upload {s['portableStageMs'] / 1000:.2f} s)")
for e in s.get("sources", []):
    if e.get("status") != "loaded":
        print(f"  STRATA {e['source']}: {e['status']}: {e.get('reason', '')} (build {e['buildMs'] / 1000:.1f} s){' -> cook rewritten' if e.get('written') else ''}")
PY
}
# STRATA builds its cluster hierarchy on first load (minutes for ~1.4 M triangles): cook it once
# into scene/strata/cooked (strata.json "cooked"), later loads read it in well under a second.
# A cook pass is an ordinary run with AIVERSE_STRATA_COOK_REFRESH=1 (run_cam): it writes the cook of
# every source it had to build straight into scene/strata/cooked (atomic per file, no rename step).
if [ "$MODE" != walk ] && [ -f "$SCENE/strata.json" ] && [ ! -f "$SCENE/strata/cooked/.lod-gallery" ]; then
  echo "--- STRATA: cooking the cluster hierarchy (only missing or stale sources; a few minutes)"
  if [ -d "$SCENE/strata/cooked.tmp" ]; then   # an interrupted cook of the old two-step flow
    mkdir -p "$SCENE/strata/cooked"; mv "$SCENE/strata/cooked.tmp"/strata-*.stratack "$SCENE/strata/cooked/" 2>/dev/null; rmdir "$SCENE/strata/cooked.tmp" 2>/dev/null
  fi
  if [ -d "$SCENE/strata/cooked/cooked.tmp" ]; then   # old flow: mv into an existing folder nested the cook
    mv "$SCENE/strata/cooked/cooked.tmp"/strata-*.stratack "$SCENE/strata/cooked/" 2>/dev/null; rmdir "$SCENE/strata/cooked/cooked.tmp" 2>/dev/null
  fi
  mkdir -p "$SCENE/strata/cooked"
  run_cam --camera 0 --warmup 2 --samples 1 --output "$CAP/cook.json"
  echo "exit $? cook"; strata_line "$CAP/cook.json"; ls -la "$SCENE/strata/cooked"
  touch "$SCENE/strata/cooked/.lod-gallery"
fi
if [ "$MODE" = all ] || [ "$MODE" = stills ] || [ "$MODE" = verify ]; then
  n=$("$PY" -c "import json,sys;print(len(json.load(open(sys.argv[1]))['cameras']))" "$SCENE/scene.json")
  for ((i=0;i<n;i++)); do
    echo "--- camera $i"
    run_cam --camera "$i" --warmup 300 --samples 30 --output "$CAP/camera-$i.json" --capture "$CAP/camera-$i.ppm"
    echo "exit $? camera $i"; strata_line "$CAP/camera-$i.json"
    mkdir -p "$HERE/captures"; sips -s format png "$CAP/camera-$i.ppm" --out "$HERE/captures/camera-$i.png" >/dev/null 2>&1; cp "$CAP/camera-$i.json" "$HERE/captures/" 2>/dev/null
  done
  mkdir -p "$HERE/captures"
  for f in "$CAP"/camera-*.ppm; do sips -s format png "$f" --out "$HERE/captures/$(basename "${f%.ppm}").png" >/dev/null 2>&1; done
  cp "$CAP"/camera-*.json "$HERE/captures/" 2>/dev/null
  echo "STILLS DONE"
fi
if [ "$MODE" = diag ] || [ "$MODE" = verify ]; then
  # Shimmer diagnosis: 16 consecutive frames of a frozen camera per variant (one effect off each).
  D="$HERE/diag"; mkdir -p "$D"
  "$PY" - "$SCENE" "$D" <<'PY'
import json, os, sys, copy
scene, out = sys.argv[1], sys.argv[2]; base = json.load(open(os.path.join(scene, "scene.json")))
base["width"], base["height"] = 960, 540
def drop(s, kind): s["postfx"]["effects"] = [e for e in s["postfx"]["effects"] if e["type"] != kind]
variants = {"base": lambda s: None, "noTaa": lambda s: drop(s, "temporalResolve"), "noSsr": lambda s: drop(s, "screenSpaceReflections"),
            "noAo": lambda s: drop(s, "ambientOcclusion"), "noVol": lambda s: s["volumetricLight"].update(enabled=False),
            "noLuma": lambda s: s.pop("luma"), "noGi": lambda s: s.pop("dynamicGI")}
for name, f in variants.items():
    s = copy.deepcopy(base); f(s); json.dump(s, open(os.path.join(scene, f"diag-{name}.json"), "w"), indent=1)
PY
  NCAM=$("$PY" -c "import json,sys;print(len(json.load(open(sys.argv[1]))['cameras']))" "$SCENE/scene.json")
  CAMS="${DIAG_CAMS:-0 5}"; [ "$MODE" = verify ] && CAMS="$(seq 0 $((NCAM-1)) | tr '\n' ' ')"
  for cam in $CAMS; do for v in ${DIAG_VARIANTS:-base}; do
    rm -rf "$D/$v-$cam"; mkdir -p "$D/$v-$cam"
    AIVERSE_BENCH_QUICK=1 "$BIN" --scene "$SCENE/diag-$v.json" --profile full --camera $cam --warmup 120 --samples 40 --freeze-time 2 \
      --sequence "$D/$v-$cam" --output "$D/$v-$cam.json" >/dev/null 2>&1
    echo "diag $v cam $cam exit $? $("$PY" "$SRC/tools/renderbench/temporal_noise.py" "$D/$v-$cam" 2>&1 | tr -d '\n ' | cut -c1-160)"
  done; done
  for cam in $CAMS; do   # slow pan: flicker/strobing while the camera moves
    rm -rf "$D/move-$cam"; mkdir -p "$D/move-$cam"
    AIVERSE_BENCH_QUICK=1 "$BIN" --scene "$SCENE/diag-base.json" --profile full --camera $cam --warmup 120 --samples 40 --freeze-time 2 --motion-yaw 0.0004 \
      --sequence "$D/move-$cam" --output "$D/move-$cam.json" >/dev/null 2>&1
    echo "diag move cam $cam exit $? $("$PY" "$SRC/tools/renderbench/temporal_noise.py" "$D/move-$cam" 2>&1 | tr -d '\n ' | cut -c1-160)"
  done
fi
if [ "$MODE" = walktest ] || [ "$MODE" = verify ]; then   # autopilot: up the ramp into hall 2, report and capture
  AIVERSE_WALK_AUTOPILOT=1 run_cam --walk --warmup 30 --samples 30 --output "$CAP/walktest.json" --capture "$CAP/walktest.ppm"
  echo "exit $? walktest"; mkdir -p "$HERE/captures"; cp "$CAP/walktest.json" "$HERE/captures/"
  sips -s format png "$CAP/walktest.ppm" --out "$HERE/captures/walktest.png" >/dev/null 2>&1
fi
if [ "$MODE" = video ] || [ "$MODE" = verify ]; then   # offline camera tour: fixed 1/30 s steps, every frame read back, then H.264
  V="$OUT/video"; rm -rf "$V/frames"; mkdir -p "$V/frames"
  echo "--- video: rendering the camera tour frame by frame into $V/frames"
  AIVERSE_PRISMA_TEMPORAL=${AIVERSE_PRISMA_TEMPORAL:-1} AIVERSE_PRISMA_AUTO_EXPOSURE=1 run_cam --tour "$SCENE/tour.json" --warmup 120 --samples 30 --video "$V/frames" --video-fps 30 --output "$CAP/video.json"
  echo "exit $? video ($(ls "$V/frames" | wc -l | tr -d ' ') frames)"
  FF="$(command -v ffmpeg || ls /opt/homebrew/bin/ffmpeg /usr/local/bin/ffmpeg 2>/dev/null | head -1)"
  if [ -n "$FF" ]; then
    "$FF" -y -loglevel error -framerate 30 -i "$V/frames/frame_%06d.ppm" -c:v libx264 -crf 18 -preset veryfast -pix_fmt yuv420p -movflags +faststart "$V/museum-tour.tmp.mp4" \
      && mv "$V/museum-tour.tmp.mp4" "$V/museum-tour.mp4" && mkdir -p "$HERE/captures" && cp "$V/museum-tour.mp4" "$HERE/captures/" && rm -rf "$V/frames" \
      && echo "VIDEO DONE: $HERE/captures/museum-tour.mp4"
  else
    echo "VIDEO FRAMES READY (no ffmpeg on this Mac): $V/frames"
  fi
fi
if [ "$MODE" = tour ]; then
  run_live --tour "$SCENE/tour.json" --warmup 120 --samples 30 --output "$CAP/tour.json"; echo "exit $? tour"
fi
# Prepare once per build / scene (museum_prepare.py): ONE loading pass that exits after the loading screen and
# leaves the light cache, the Metal pipeline archive and the compiled Metal libraries in the scene, so the walk
# (and a package made from this scene) starts warm. Again only when the binary or scene.json is newer.
if [ "$MODE" = all ] || [ "$MODE" = prepare ]; then
  PKEY="$SCENE/.cache/prepare.key"   # scene.json content + binary: museum_terra.py rewrites scene.json every run
  KEY="$(cat "$RECIPE" "$BIN" | shasum -a 256 | cut -c1-64)"
  if [ "$MODE" = prepare ] || [ "$(cat "$PKEY" 2>/dev/null)" != "$KEY" ]; then
    echo "--- prepare: one loading pass (light cache, Metal shaders) so the walk starts warm"
    if "$PY" "$SRC/tools/renderbench/museum_prepare.py" --bench "$BIN" --scene "$SCENE" --recipe "$RECIPE"; then echo "$KEY" > "$PKEY"
    else echo "prepare failed: the walk compiles at run time"; fi
  fi
fi
if [ "$MODE" = all ] || [ "$MODE" = walk ]; then
  echo "--- walk: click the window to capture the mouse; Esc releases it, Esc again quits"
  run_live --walk --warmup 60 --samples 30 --output "$CAP/walk.json"
  result=$?; [ "$result" -eq 0 ] || exit "$result"
  echo "exit $result walk"; strata_line "$CAP/walk.json"
fi
echo "=== finished $(date)"
