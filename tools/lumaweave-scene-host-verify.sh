#!/usr/bin/env bash
# Required integration checks; skips/missing tests are not acceptance.
set -euo pipefail
root="$(cd "$(dirname "$0")/.." && pwd -P)"
platform="$(uname -s)"
case "$platform" in
  Darwin)
    . "$root/tools/env/build_volume.sh"
    volume="$(aiverse_build_volume || true)"
    if [[ $# -eq 0 ]]; then
      [[ -n "$volume" && -d "$volume/AIVERSE-builds" ]] || {
        echo "Mount the build volume (BUILD_VOLUME) or supply an explicit build directory" >&2; exit 2;
      }
    fi
    build_default="$volume/AIVERSE-builds/lumaweave-scene-host"
    ;;
  Linux) build_default="$HOME/AIVERSE-builds/lumaweave-scene-host" ;;
  *) echo "Use a macOS Metal or Linux EGL host" >&2; exit 2 ;;
esac
build="${1:-$build_default}"
jobs="${AIVERSE_JOBS:-4}"
mkdir -p "$build"
build="$(cd "$build" && pwd -P)"
run="$(mktemp -d "$build/evidence.XXXXXX")"
echo "Evidence: $run"
if [[ -n "$(git -C "$root" status --porcelain --untracked-files=no)" ]]; then
  echo "Tracked checkout is dirty; commit/stash changes before acceptance" >&2
  exit 2
fi
head="$(git -C "$root" rev-parse HEAD)"
printf '%s\n' "$head" | tee "$run/head.txt"
git -C "$root" status --short > "$run/git-status.txt"
uname -a > "$run/host.txt"
node --version >> "$run/host.txt"
npm --version >> "$run/host.txt"
cmake --version >> "$run/host.txt"
# Studio imports shared schemas, branding and other repository-relative
# assets. A partial directory archive is not a valid build input.
# Use the ENTIRE tracked tree at the recorded HEAD, on the build volume.
# Remove the temporary source/dependency tree on success OR failure;
# preserve only logs, lockfile and successful web bundle in evidence.
webstage="$(mktemp -d "$build/web-stage.XXXXXX")"
cleanup_webstage() {
  rm -rf -- "$webstage"
}
trap cleanup_webstage EXIT
webroot="$webstage/apps/studio-web"
echo "Staging complete tracked tree: $head"
git -C "$root" archive --format=tar "$head" | tar -xf - -C "$webstage"
# Check both previously reported cross-package paths before npm.
for required in \
  "$webroot/src/panels/generated/../../../../editor/core/type-blocks.json" \
  "$webroot/src/../../../engine/assets/branding/mark.png"; do
  if [[ ! -s "$required" ]]; then
    echo "Missing tracked Studio input: $required" >&2
    exit 2
  fi
done
# Also keep npm's download cache off the internal system disk.
export npm_config_cache="$build/npm-cache"
(
  cd "$webroot"
  if [[ -f package-lock.json ]]; then
    npm ci --no-audit --no-fund
  else
    npm install --no-audit --no-fund
  fi
  if [[ -f package-lock.json ]]; then
    cp package-lock.json "$run/web-package-lock.json"
  fi
  npm run build
  npm run test:lighting
  npm run test:bridge
) 2>&1 | tee "$run/web.log"
test -s "$webroot/dist/index.html"
mv "$webroot/dist" "$run/web-dist"
cleanup_webstage
trap - EXIT
# CMake uses the original native checkout. Refuse an intervening tracked
# edit or checkout switch rather than combining two source revisions.
if [[ "$(git -C "$root" rev-parse HEAD)" != "$head" ||
      -n "$(git -C "$root" status --porcelain --untracked-files=no)" ]]; then
  echo "Native checkout changed during web build" >&2
  exit 2
fi

targets=(aiverse_gfx_header_include_guard_test aiverse_client
  aiverse_hybrid_ao_scene_policy_test
  aiverse_lumaweave_hybrid_ao_geometry_cooker_test
  aiverse_lumaweave_hybrid_ao_gpu_layout_test
  aiverse_lumaweave_hybrid_ao_alpha_registry_test
  aiverse_lumaweave_hybrid_ao_transmission_math_test
  aiverse_lumaweave_hybrid_ao_spatial_mips_test
  aiverse_gles_compute_source_test
  aiverse_lighting_lumaweave_exact_test)
tests=(gfx_header_include_guard hybrid_ao_scene_policy lumaweave_hybrid_ao_geometry_cooker
  lumaweave_hybrid_ao_gpu_layout lumaweave_hybrid_ao_alpha_registry
  lumaweave_hybrid_ao_transmission_math lumaweave_hybrid_ao_spatial_mips
  gles_compute_source lighting_lumaweave_exact skill_catalog skill_routing skill_audit)
studio=OFF
if [[ "$platform" == Darwin ]]; then
  studio=ON
  targets+=(aiverse_studio aiverse_studio_render_lighting_tests
    aiverse_studio_metal_lighting_tests aiverse_client_controls_frame aiverse_client_hybrid_ao_frame)
  tests+=(studio_render_lighting studio_metal_lighting client_controls_frame client_hybrid_ao_frame)
else
  targets+=(aiverse_lumaweave_gles_compute_test aiverse_lumaweave_gles_pbr_test)
  tests+=(lumaweave_gles_compute lumaweave_gles_pbr)
fi

cmake -S "$root" -B "$build/native" -DCMAKE_BUILD_TYPE=Release \
  -DAIVERSE_BUILD_TESTS=ON -DAIVERSE_BUILD_CLIENT=ON -DAIVERSE_BUILD_TOOLS=ON \
  -DAIVERSE_BUILD_STUDIO_HTML5="$studio" \
  -DAIVERSE_STUDIO_WEB_DIST="$run/web-dist" 2>&1 | tee "$run/configure.log"
# Compile the actual shared hybrid owner/registry/composite CPU fixture
# before the large client and Studio translation units.
cmake --build "$build/native" --config Release --target aiverse_gfx_header_include_guard_test \
  aiverse_lumaweave_hybrid_ao_gpu_layout_test \
  --parallel "$jobs" 2>&1 | tee "$run/early-regression-build.log"
ctest --test-dir "$build/native" -C Release --no-tests=error \
  --output-on-failure -R '^(gfx_header_include_guard|lumaweave_hybrid_ao_gpu_layout)$' \
  2>&1 | tee "$run/early-regression-ctest.log"
cmake --build "$build/native" --config Release --target "${targets[@]}" \
  --parallel "$jobs" 2>&1 | tee "$run/build.log"
regex="$(IFS='|'; echo "${tests[*]}")"
printf '%s\n' "${tests[@]}" > "$run/expected-tests.txt"
ctest --test-dir "$build/native" -C Release --no-tests=error \
  --output-on-failure -V -R "^($regex)$" --output-junit "$run/ctest.xml" \
  2>&1 | tee "$run/ctest.log"
python3 - "$run" <<'PY'
import collections
import pathlib
import sys
import xml.etree.ElementTree as ET

run = pathlib.Path(sys.argv[1])
expected = set((run / "expected-tests.txt").read_text().splitlines())
cases = list(ET.parse(run / "ctest.xml").iter("testcase"))
counts = collections.Counter(c.get("name") for c in cases)
bad = [name for name in sorted(expected) if counts[name] != 1]
for c in cases:
    if (c.get("name") not in expected or
        c.get("status", "run") != "run" or
        any(c.find(tag) is not None for tag in ("failure", "error", "skipped"))):
        bad.append(c.get("name"))
if bad:
    raise SystemExit("Required tests missing, duplicated, skipped or failed: " + ", ".join(sorted(set(bad))))
print(f"Required CTest cases passed: {len(expected)}/{len(expected)}")
PY
if [[ "$platform" == Darwin ]]; then
  grep -Fq '[hybrid-ao-metal-pipeline] 23/23 compiled' "$run/ctest.log"
  if [[ "${AIVERSE_REQUIRE_NATIVE_AO:-1}" == 1 ]]; then
    grep -Fq '[hybrid-ao-native-metal-pipeline] 8/8 compiled' "$run/ctest.log"
    grep -Fq '[hybrid-ao-native-metal] shared geometry, evidence, counters, stale fence, invalid indices PASS' "$run/ctest.log"
  else
    echo "Native hardware AO acceptance not required by explicit override" | tee "$run/native-ao-portable-only.txt"
  fi
  grep -F '[hybrid-ao-metal-hdr] 8 images 768 channels max_error=' "$run/ctest.log" | grep -Fq 'direct/indirect and refusal PASS'
  grep -Fq '[hybrid-ao-studio] admission, consumption, revocation and off PASS' "$run/ctest.log"
  grep -Fq '[hybrid-ao-client] map override, refusal, reset, invalid policy and re-enable PASS' "$run/ctest.log"
fi
echo "Scene-host integration checks PASS: $run"
