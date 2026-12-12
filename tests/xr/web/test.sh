#!/usr/bin/env bash
# WebXR host browser test: build with Emscripten, run in headless Chromium (Playwright) with a mocked navigator.xr.
# Needs em++ on PATH (emsdk) and Node with playwright. Usage: tests/xr/web/test.sh [build-dir]
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
out="${1:-${TMPDIR:-/tmp}/aiverse-webxr-host-test}"
"$here/build.sh" "$out"
node "$here/run.mjs" "$out"
