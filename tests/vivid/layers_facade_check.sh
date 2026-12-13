#!/usr/bin/env bash
# VIVID layers and Human Creator facade (docs/vivid.md § Layers and the Human Creator facade).
# Usage: tests/vivid/layers_facade_check.sh <build-dir>   (a configured tree with the vivid tests and Studio built)
# Prints no absolute paths: the build directory is shown as $BUILD.
set -euo pipefail
root="$(cd "$(dirname "$0")/../.." && pwd)"
build="${1:?build directory}"
cd "$root"
python3 tools/layers/check_layers.py
python3 tests/layers_subsystems_test.py 2>&1
(cd apps/studio-web && node --experimental-strip-types --test tests/humanCreatorFacade.test.mjs tests/humanCreatorSchema.test.mjs tests/humanLookSchema.test.mjs 2>&1 | grep -E '^(not ok|# (tests|pass|fail))')
ctest --test-dir "$build" -R 'vivid|studio_building_bridge' --output-on-failure 2>&1 | sed -e "s#$build#\$BUILD#g" -e "s#$root#\$ROOT#g"
