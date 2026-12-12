#!/usr/bin/env bash
# Human Creator plugin (docs/vivid.md § Human Creator plugin): Studio's plugin API and the plugin package.
# Usage: tests/vivid/human_creator_plugin_check.sh [plugin-checkout]
#   Without an argument: studio-web typecheck, plugin runtime/dock tests and the native Human Creator facade test.
#   With a checkout of chromealex/AIVERSE-SDK-HumanCreator: also builds the plugin against THIS engine tree
#   (AIVERSE_ROOT), runs its tests, packages it and has Studio's plugin manager verify the archive.
# Prints no absolute paths.
set -euo pipefail
root="$(cd "$(dirname "$0")/../.." && pwd)"
cd "$root/apps/studio-web"
npx tsc --noEmit -p . && echo "studio-web typecheck OK"
npm run -s test:dock 2>&1 | grep -E '^(not ok|# (tests|pass|fail))'
npm run -s test:human 2>&1 | grep -E '^(not ok|# (tests|pass|fail))'
if [ -n "${1:-}" ]; then
  cd "$1"
  export AIVERSE_ROOT="$root"
  python3 tools/engine.py verify | sed "s#$root#\$ROOT#g"
  node tools/build.mjs
  node --test tests/*.test.mjs 2>&1 | grep -E '^(not ok|# (tests|pass|fail))'
  node --experimental-strip-types --test tests/web/*.test.mjs 2>&1 | grep -E '^(not ok|# (tests|pass|fail))'
  python3 tools/package.py >/dev/null
  python3 tests/package_check.py
fi
