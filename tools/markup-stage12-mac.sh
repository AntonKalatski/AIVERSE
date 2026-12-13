#!/usr/bin/env bash
# Focused MARKUP acceptance. Does not replace interactive Studio or merged-tree QA.
set -euo pipefail
# Fail before expensive builds if a later compound command is malformed.
bash -n "${BASH_SOURCE[0]}"
automated_only=0
with_release=0
with_mcp=0
with_bridge_build=0
for arg in "$@"; do
    case "$arg" in
        --automated-only) automated_only=1 ;;
        --with-release) with_release=1 ;;
        --with-mcp) with_mcp=1 ;;
        --with-bridge-build) with_bridge_build=1 ;;
        *) echo 'Usage: markup-stage12-mac.sh [--automated-only] [--with-release] [--with-mcp] [--with-bridge-build]' >&2; exit 2 ;;
    esac
done
[[ "$(uname -s)" == Darwin ]] || { echo 'MARKUP native acceptance requires macOS and Metal.' >&2; exit 2; }
: "${BUILD_ROOT:?Set BUILD_ROOT to the designated external build directory.}"
[[ -d "$BUILD_ROOT" ]] || { echo 'External build directory unavailable.' >&2; exit 2; }
source_dir="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd -P)"
cd "$source_dir"
sha="$(git rev-parse HEAD)"
[[ -z "$(git status --porcelain --untracked-files=all)" ]] || { echo 'Use a clean checkout, including untracked files.' >&2; exit 2; }
printf 'Tested source SHA: %s\n' "$sha"
jobs="${AIVERSE_JOBS:-8}"
[[ "$jobs" =~ ^[1-9][0-9]*$ ]] || { echo 'Invalid AIVERSE_JOBS.' >&2; exit 2; }
node -e 'if(Number(process.versions.node.split(".")[0])<22)process.exit(1)'
root="$BUILD_ROOT/markup-stage12-$(uname -m)"
mkdir -p "$root"
web_root="$(mktemp -d "$root/web.XXXXXX")"
# Preserve repo-relative imports of the generated Project panel and shared branding.
git archive "$sha" apps/studio-web apps/editor/core/type-blocks.json engine/assets/branding/mark.png | tar -xf - -C "$web_root"
[[ -s "$web_root/apps/editor/core/type-blocks.json" ]] || { echo 'Missing archived Studio type-block schema.' >&2; exit 2; }
web="$web_root/apps/studio-web"
export npm_config_cache="$root/npm-cache"
npm --prefix "$web" install --no-audit --no-fund
npm --prefix "$web" run typecheck
npm --prefix "$web" run test:web
npm --prefix "$web" run build
build="$root/native"
cmake -S . -B "$build" -DCMAKE_BUILD_TYPE=Debug -DCMAKE_OSX_ARCHITECTURES="$(uname -m)" \
    -DAIVERSE_BUILD_TESTS=ON -DAIVERSE_BUILD_EDITOR=OFF -DAIVERSE_BUILD_CLIENT=ON \
    -DAIVERSE_CLIENT_BUNDLE_CONTENT=OFF -DAIVERSE_BUILD_TOOLS=ON \
    -DAIVERSE_BUILD_STUDIO_HTML5=ON -DAIVERSE_STUDIO_MARKUP_LOCAL_OBJECT=ON \
    -DAIVERSE_STUDIO_WEB_DIST="$web/dist"
# These are the existing CMake targets; a missing target fails the run.
tests=(session ui_coverage alpha_stats reactive_stats post_execution studio_capture
       agent_journal fresh_recheck shortcut_input drawing_input view agent_review history frame_delivery native_identity
       reviewed_draft object_authority object_outcome object_transaction refresh scene_capture
       edits redact clip perf repro)
targets=(aiverse_client aiverse_studio aiversemcp aiverse_markup_opaque_metal aiverse_studio_scene_capture_generation_tests aiverse_studio_panel_input_tests)
for test in "${tests[@]}"; do targets+=("aiverse_markup_${test}_tests"); done
cmake --build "$build" --config Debug --parallel "$jobs" --target "${targets[@]}"
# Use a unique report so stale successful JUnit output cannot mask a failed run.
report_dir="$(mktemp -d "$root/acceptance.XXXXXX")"
ctest --test-dir "$build" -C Debug --output-on-failure --no-tests=error \
    --output-junit "$report_dir/markup.xml" -R '^(markup_.*|studio_scene_capture_generation|studio_panel_input)$' \
    -E '^markup_opaque_vulkan$'
# CTest can succeed with skipped GPU cases. Require each expected case actually passed.
python3 - "$report_dir/markup.xml" "${tests[@]}" <<'PY'
import sys
import xml.etree.ElementTree as ET
root = ET.parse(sys.argv[1]).getroot()
cases = {case.attrib['name']: case for case in root.iter('testcase')}
required = {'markup_' + name for name in sys.argv[2:]} | {'markup_opaque_metal', 'studio_scene_capture_generation', 'studio_panel_input'}
failed = sorted(name for name in required if name not in cases or
                cases[name].get('status') in ('notrun', 'disabled', 'skipped') or
                any(cases[name].find(tag) is not None for tag in ('failure', 'error', 'skipped')))
if failed:
    raise SystemExit('Required MARKUP tests missing, skipped or failed: ' + ', '.join(failed))
print('Required focused CTest cases passed:', len(required))
PY
if [[ "$with_release" == 1 ]]; then
    # Separate cache; compile the regular standalone release client and the
    # portable clip/perf/fresh fixtures. This is not a packaged runtime audit.
    release="$root/native-release"
    cmake -S . -B "$release" -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_ARCHITECTURES="$(uname -m)" \
        -DAIVERSE_BUILD_TESTS=ON -DAIVERSE_BUILD_EDITOR=OFF -DAIVERSE_BUILD_CLIENT=ON \
        -DAIVERSE_CLIENT_BUNDLE_CONTENT=OFF -DAIVERSE_BUILD_TOOLS=OFF \
        -DAIVERSE_BUILD_STUDIO_HTML5=OFF -DAIVERSE_STUDIO_MARKUP_LOCAL_OBJECT=OFF
    cmake --build "$release" --config Release --parallel "$jobs" --target aiverse_client \
        aiverse_markup_clip_tests aiverse_markup_perf_tests aiverse_markup_fresh_recheck_tests
    ctest --test-dir "$release" -C Release --output-on-failure --no-tests=error \
        --output-junit "$report_dir/markup-release.xml" -R '^markup_(clip|perf|fresh_recheck)$'
    python3 - "$report_dir/markup-release.xml" <<'PY'
import sys
import xml.etree.ElementTree as ET
cases = {c.attrib['name']: c for c in ET.parse(sys.argv[1]).getroot().iter('testcase')}
required = {'markup_clip', 'markup_perf', 'markup_fresh_recheck'}
if any(n not in cases or cases[n].get('status') in ('notrun','disabled','skipped') or
       any(cases[n].find(tag) is not None for tag in ('failure','error','skipped')) for n in required):
    raise SystemExit('Required Release fixtures missing, skipped or failed')
print('Release client compiled; three portable Release fixtures passed (not runtime acceptance).')
PY
fi
if [[ "$with_bridge_build" == 1 ]]; then
    # Compile code behind AIVERSE_BRIDGE_ORIGIN in a distinct Debug cache.
    # A reserved invalid hostname and synthetic project hash: compile only,
    # never launch, pair, upload or contact a service with this build.
    bridge_build="$root/native-bridge-debug"
    synthetic_project="$(printf '%064d' 0)"
    cmake -S . -B "$bridge_build" -DCMAKE_BUILD_TYPE=Debug -DCMAKE_OSX_ARCHITECTURES="$(uname -m)" \
        -DAIVERSE_BUILD_TESTS=OFF -DAIVERSE_BUILD_EDITOR=OFF -DAIVERSE_BUILD_CLIENT=ON \
        -DAIVERSE_CLIENT_BUNDLE_CONTENT=OFF -DAIVERSE_BUILD_TOOLS=OFF \
        -DAIVERSE_BUILD_STUDIO_HTML5=OFF \
        -DAIVERSE_BRIDGE_ORIGIN=https://markup-compile.invalid \
        -DAIVERSE_BRIDGE_BUILD="$sha" -DAIVERSE_BRIDGE_PROJECT="$synthetic_project"
    cmake --build "$bridge_build" --config Debug --parallel "$jobs" --target aiverse_client
    echo 'Bridge-enabled standalone Debug client compiled (synthetic identity, compile only).'
fi
if [[ "$with_mcp" == 1 ]]; then
    # Workspace registry and bundled executable are independent of Agent Bridge.
    ctest --test-dir "$build" -C Debug --output-on-failure --no-tests=error \
        --output-junit "$report_dir/markup-mcp.xml" -R '^studio_(mcp_registry|standalone_bundle)$'
    python3 - "$report_dir/markup-mcp.xml" <<'PY'
import sys
import xml.etree.ElementTree as ET
cases = {c.attrib['name']: c for c in ET.parse(sys.argv[1]).getroot().iter('testcase')}
required = {'studio_mcp_registry', 'studio_standalone_bundle'}
if any(n not in cases or cases[n].get('status') in ('notrun','disabled','skipped') or
       any(cases[n].find(tag) is not None for tag in ('failure','error','skipped')) for n in required):
    raise SystemExit('Required Workspace MCP tests missing, skipped or failed')
print('Workspace MCP registry and Studio bundle checks passed.')
PY
    # Caller supplies a pre-installed isolated Python environment; never install
    # packages or reuse an actual project/session credential in the runner.
    bridge_python="${AIVERSE_BRIDGE_PYTHON:-python3}"
    "$bridge_python" -B tools/agent_bridge/audit_markup.py
    "$bridge_python" -B -m unittest discover -s tests/agent_bridge -p 'test_*.py'
fi
python3 tools/skills/catalog.py check
[[ "$(git rev-parse HEAD)" == "$sha" && -z "$(git status --porcelain --untracked-files=all)" ]] || { echo 'Checkout changed during verification.' >&2; exit 1; }
echo 'Focused automated MARKUP checks passed; live native capture, agent and retention workflow still require interactive acceptance.'
if [[ "$automated_only" == 1 ]]; then
    echo 'AUTOMATED-ONLY: no strict readiness or interactive acceptance claimed.'
else
    python3 tools/agents/check_feature.py docs/features/aiverse-markup.json --ready
fi
