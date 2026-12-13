#!/bin/bash
# Ray-traced reflections (PRISMA rayTracedReflections) on a Mac (Metal) or Linux (Vulkan): builds
# aiverse_renderbench on the build volume (macOS) and captures a scene in every reflection mode.
#   tools/renderbench/rt_reflections.command                    built-in scene (metal floor, objects,
#                                                               an emissive panel behind the camera)
#   tools/renderbench/rt_reflections.command <scene.json>       any renderbench scene
#   tools/renderbench/rt_reflections.command <scene.json> full  one mode: off|ssr|hybrid|full
#   RT_PREVIEW=30 tools/renderbench/rt_reflections.command <scene.json> hybrid   live window for 30 s
#   RT_JSON='{"maxRoughness":0.7,"shadowRays":true}' ...       extra rayTracedReflections parameters
#   RT_PROFILE=full ...                                         renderbench profile (museum scenes use full)
#   RT_BOUNCES=2 RT_DENOISE=0 tools/renderbench/rt_reflections.command "" full   bounces / denoiser on|off
#                                                               (merged into RT_JSON; "" = built-in scene)
#   tools/renderbench/rt_reflections.command "" denoise         sweep, mode full: raw (no denoiser, no
#                                                               temporal) / temporal only / denoiser;
#                                                               built-in scene with a rough floor (0.35)
#   tools/renderbench/rt_reflections.command "" bounces         sweep, mode full: bounces 1 / 2 / 3; built-in
#                                                               scene with a mirror wall behind the objects
#   RT_SCENE_ARGS="--floor-roughness 0.4 --mirror-wall"        built-in scene options (scene generator)
#   RT_QUALITY=low|medium|high|ultra RT_GLASS=1 RT_HIT_AO=1 ...  preset / glass layers / AO at hits (rt/shading-complete,
#                                                               merged into RT_JSON like RT_BOUNCES)
#   tools/renderbench/rt_reflections.command "" glass           sweep, mode full: glass off / on; built-in scene
#                                                               with a glass cube (--glass)
#   tools/renderbench/rt_reflections.command "" quality         sweep: quality low / medium / high / ultra
#                                                               (mode from the preset), built-in scene with --glass
#   RT_PROFILE=full RT_CAMERA=8 tools/renderbench/rt_reflections.command <scene.json> cost
#                                                               cost sweep (rt/fixes-m3): ssr only, then RT_COST_MODE
#                                                               (default hybrid) with the scene's own RT block, and that
#                                                               block minus one feature at a time (hit AO, shadow rays,
#                                                               glass, denoiser 1 iteration / off, scale 0.35, bounces 1);
#                                                               prints the GPU ms of each and the saving vs the full set.
#                                                               "adaptive": false in every run (no governor steps)
# Modes rewrite only the scene's PRISMA effects (renderbench --rt-reflections): off = no SSR/RT,
# ssr = screenSpaceReflections (surface G-buffer), hybrid = SSR + rayTracedReflections hybrid,
# full = rayTracedReflections full. Captures + reports go to $OUT/captures (printed at the end);
# grid.png puts off / ssr / hybrid / full side by side when Python Pillow is available.
# Linux: run under a display (xvfb-run -a ...), Vulkan with VK_KHR_ray_query (lavapipe works).
set -u
SRC="$(cd "$(dirname "$0")/../.." && pwd)"
SCENE_IN="${1:-}"
MODES="${2:-all}"
[ "$MODES" = all ] && MODES="off ssr hybrid full"

if [ "$(uname)" = Darwin ]; then
  K=""
  . "$SRC/tools/env/build_volume.sh"   # BUILD_VOLUME, ~/.config/aiverse/build-volume or the only mounted volume with AIVERSE-builds/
  v="$(aiverse_build_volume || true)"
  if [ -n "$v" ] && [ -d "$v" ] && [ -w "$v" ]; then K="$v"; fi
  if [ -z "$K" ]; then echo "The build volume is not mounted or not writable (set BUILD_VOLUME) - stopping (no internal-disk fallback)."; exit 1; fi
  OUT="$K/AIVERSE-builds/rt-reflections"
else
  OUT="${RT_OUT:-$SRC/build/rt-reflections}"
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
echo "=== $(date) source $(git -C "$SRC" rev-parse --short HEAD) modes: $MODES"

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
cmake --build "$BUILD" --config Release --target aiverse_rt_reflections_params_test --parallel >/dev/null 2>&1 || echo "(aiverse_rt_reflections_params_test not built here - skipped)"
BENCH="$BUILD/aiverse_renderbench"; [ -x "$BENCH" ] || BENCH="$BUILD/Release/aiverse_renderbench"
PARAMS="$BUILD/aiverse_rt_reflections_params_test"; [ -x "$PARAMS" ] || PARAMS="$BUILD/Release/aiverse_rt_reflections_params_test"
"$PARAMS" 2>&1 | tail -1 || true

# Runs: "name rtmode json". Sweeps (denoise / bounces) are mode full with per-run parameters.
merge_json() {   # merge_json '<base json>' '<extra json>' -> merged object (RT_BOUNCES / RT_DENOISE applied last)
  python3 - "$1" "$2" "${RT_BOUNCES:-}" "${RT_DENOISE:-}" "${RT_QUALITY:-}" "${RT_GLASS:-}" "${RT_HIT_AO:-}" <<'PY'
import json, sys
o = {}
for t in sys.argv[1:3]:
    if t.strip(): o.update(json.loads(t))
if sys.argv[3]: o["bounces"] = int(sys.argv[3])
if sys.argv[4]: o["denoise"] = sys.argv[4] not in ("0", "false", "off")
if sys.argv[5]: o["quality"] = sys.argv[5]
if sys.argv[6]: o["glass"] = sys.argv[6] not in ("0", "false", "off")
if sys.argv[7]: o["hitAo"] = sys.argv[7] not in ("0", "false", "off")
print(json.dumps(o))
PY
}
RUNS=()
SCENE_ARGS="${RT_SCENE_ARGS:-}"
case "$MODES" in
  denoise)
    [ -z "$SCENE_ARGS" ] && SCENE_ARGS="--floor-roughness 0.35"
    RUNS=("full-raw full {\"denoise\":false,\"temporal\":false}" "full-temporal full {\"denoise\":false}"
          "full-denoised full {\"denoise\":true}") ;;
  bounces)
    [ -z "$SCENE_ARGS" ] && SCENE_ARGS="--mirror-wall"
    RUNS=("full-b1 full {\"bounces\":1}" "full-b2 full {\"bounces\":2}" "full-b3 full {\"bounces\":3}") ;;
  glass)
    [ -z "$SCENE_ARGS" ] && SCENE_ARGS="--glass"
    RUNS=("full-noglass full {\"glass\":false}" "full-glass full {\"glass\":true}") ;;
  cost)
    CM="${RT_COST_MODE:-hybrid}"
    RUNS=("cost-ssr ssr {}" "cost-all $CM {\"adaptive\":false}" "cost-no-hitao $CM {\"adaptive\":false,\"hitAo\":false}"
          "cost-no-shadowrays $CM {\"adaptive\":false,\"shadowRays\":false}" "cost-no-glass $CM {\"adaptive\":false,\"glass\":false}"
          "cost-denoise1 $CM {\"adaptive\":false,\"denoiseIterations\":1}" "cost-no-denoise $CM {\"adaptive\":false,\"denoise\":false}"
          "cost-scale035 $CM {\"adaptive\":false,\"resolutionScale\":0.35}" "cost-bounces1 $CM {\"adaptive\":false,\"bounces\":1}") ;;
  quality)
    [ -z "$SCENE_ARGS" ] && SCENE_ARGS="--glass"
    RUNS=("q-low hybrid {\"quality\":\"low\"}" "q-medium hybrid {\"quality\":\"medium\"}"
          "q-high hybrid {\"quality\":\"high\"}" "q-ultra full {\"quality\":\"ultra\"}") ;;
  *) for mode in $MODES; do RUNS+=("$mode $mode {}"); done ;;
esac
if [ -z "$SCENE_IN" ]; then   # built-in scene (procedural glTF, no external assets)
  # shellcheck disable=SC2086
  python3 "$SRC/tools/renderbench/rt_reflections_scene.py" "$OUT/scene" off $SCENE_ARGS >/dev/null || exit 1
  SCENE_IN="$OUT/scene/scene-off.json"
fi

# A museum-like scene with a STRATA cook (strata.json "cooked"): rewrite a missing / stale cook once
# instead of rebuilding the cluster hierarchy on every run (renderbench logs "STRATA cook ...").
export AIVERSE_STRATA_COOK_REFRESH="${AIVERSE_STRATA_COOK_REFRESH:-1}"
status=0
NAMES=()
for run in "${RUNS[@]}"; do
  name="${run%% *}"; rest="${run#* }"; mode="${rest%% *}"; runJson="${rest#* }"
  NAMES+=("$name")
  ARGS=(--scene "$SCENE_IN" --camera "${RT_CAMERA:-0}" --rt-reflections "$mode")
  [ -n "${RT_PROFILE:-}" ] && ARGS+=(--profile "$RT_PROFILE")
  JSON="$(merge_json "${RT_JSON:-}" "$runJson")"
  # Sweep parameters win over RT_BOUNCES / RT_DENOISE for the swept key.
  [ "$runJson" != "{}" ] && JSON="$(python3 -c 'import json,sys; a=json.loads(sys.argv[1]); a.update(json.loads(sys.argv[2])); print(json.dumps(a))' "$JSON" "$runJson")"
  [ "$JSON" != "{}" ] && ARGS+=(--rt-reflections-json "$JSON")
  if [ -n "${RT_PREVIEW:-}" ]; then
    AIVERSE_BENCH_QUICK=1 "$BENCH" "${ARGS[@]}" --preview-seconds "$RT_PREVIEW" --warmup 5 --samples 1 \
      --output "$CAP/rt-reflections-$name.json" || status=1
  else
    AIVERSE_BENCH_QUICK=1 "$BENCH" "${ARGS[@]}" --warmup "${RT_WARMUP:-24}" --samples 3 \
      --output "$CAP/rt-reflections-$name.json" --capture "$CAP/rt-reflections-$name.ppm" || status=1
    if command -v sips >/dev/null 2>&1 && [ -f "$CAP/rt-reflections-$name.ppm" ]; then
      sips -s format png "$CAP/rt-reflections-$name.ppm" --out "$CAP/rt-reflections-$name.png" >/dev/null 2>&1 || true
    fi
  fi
  python3 - "$CAP/rt-reflections-$name.json" "$mode" "$name" "$JSON" <<'PY' || status=1
import json, sys
r = json.load(open(sys.argv[1])); mode = sys.argv[2]; name = sys.argv[3]
rt = r.get("rtReflections", {}); sc = r.get("rayTracing", {})
print(f"{name:14s} {sys.argv[4]}\n    complete: {r.get('complete')} {r.get('error') or ''}| traced: {rt.get('traced')} hybrid: {rt.get('hybrid')}"
      f" temporal: {rt.get('temporal')} image: {rt.get('width')}x{rt.get('height')} instances: {rt.get('instances')}"
      f" reason: '{rt.get('reason', '')}' | TLAS instances: {sc.get('instances')} BLAS: {sc.get('blasCached')}")
if mode in ("hybrid", "full"):
    print(f"    bounces: {rt.get('bounces')}/{rt.get('bouncesRequested')} mean path: {rt.get('meanPathLength')}"
          f" rays/traced px: {rt.get('raysPerTracedPixel')} traced share: {rt.get('tracedShare')}"
          f" | denoise: {rt.get('denoise')} iterations: {rt.get('denoiseIterations')} passes: {rt.get('denoisePasses')}"
          f" reason: '{rt.get('denoiseReason', '')}'")
    print(f"    glass: {rt.get('glass')} hitAo: {rt.get('hitAo')} luma lights: {rt.get('lumaLights')}"
          f" | quality: '{rt.get('quality', '')}' tier: {rt.get('tier')} (ceiling {rt.get('tierCeiling')})"
          f" governor level: {rt.get('governorLevel')} scale: {rt.get('appliedResolutionScale')}")
st = (r.get("streaming") or {}).get("strata") or r.get("geometrySceneStrata")
if st:
    print(f"    STRATA load: cooked {st['loaded']} loaded / {st['missing']} missing / {st['stale']} stale, {st['rebuilt']} rebuilt,"
          f" {st['written']} written | worker {st['workerStageMs'] / 1000:.2f} s (build {st['buildMs'] / 1000:.1f} s)"
          f" | owner {st['ownerLoadMs'] / 1000:.2f} s")
ok = bool(r.get("complete")) and (mode in ("off", "ssr") or bool(rt.get("traced")))
sys.exit(0 if ok else 1)
PY
done
python3 - "$CAP" ${NAMES[@]+"${NAMES[@]}"} <<'PY' 2>/dev/null || true
import os, sys
from PIL import Image
cap, names = sys.argv[1], sys.argv[2:]
ims = [Image.open(os.path.join(cap, f"rt-reflections-{n}.ppm")) for n in names
       if os.path.exists(os.path.join(cap, f"rt-reflections-{n}.ppm"))]
if len(ims) == len(names) and len(ims) > 1:
    w, h = ims[0].size
    cols = 2 if len(ims) == 4 else len(ims)
    rows = (len(ims) + cols - 1) // cols
    grid = Image.new("RGB", (w * cols, h * rows))
    for i, im in enumerate(ims): grid.paste(im, ((i % cols) * w, (i // cols) * h))
    out = os.path.join(cap, "rt-reflections-grid-" + "-".join(names) + ".png")
    grid.save(out); print("grid:", out)
PY
if [ "$MODES" = cost ]; then   # GPU ms per run of the cost sweep (mean of the measured frames)
  python3 - "$CAP" ${NAMES[@]+"${NAMES[@]}"} <<'PY' || true
import json, os, sys
cap, names = sys.argv[1], sys.argv[2:]
ms = {}
for n in names:
    try:
        r = json.load(open(os.path.join(cap, f"rt-reflections-{n}.json")))
        v = [f["gpuMs"] for f in r.get("frames", []) if isinstance(f.get("gpuMs"), (int, float))]
        ms[n] = sum(v) / len(v) if v else None
    except Exception:
        ms[n] = None
base = ms.get("cost-all")
print("cost sweep (GPU ms per frame):")
for n in names:
    v = ms[n]
    if v is None: print(f"  {n:20s} -"); continue
    d = f"  saves {base - v:7.2f} ms" if base and n not in ("cost-all", "cost-ssr") else ""
    print(f"  {n:20s} {v:8.2f}{d}")
if base and ms.get("cost-ssr") is not None:
    print(f"  RT cost over SSR: {base - ms['cost-ssr']:.2f} ms")
PY
fi
echo "captures: $CAP"
exit $status
