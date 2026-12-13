#!/usr/bin/env bash
# Dependency-light AIVERSE Studio validation. Does NOT prove Metal/WebView parity.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
cd "$ROOT"

# The portable Preview contracts have no engine link, Node or GPU dependency.
# Run the same function in the full headless gate and the focused mode.
preview_contracts() (
  compiler="${CXX:-c++}"
  command -v "$compiler" >/dev/null 2>&1 || { echo "Missing: $compiler" >&2; exit 2; }
  temp_dir="$(mktemp -d)"
  trap 'rm -rf "$temp_dir"' EXIT
  for item in StudioPreviewSessionsTests StudioPreviewReadbackTests \
    StudioPreviewWebOwnersTests StudioSceneCaptureGenerationTests
  do
    echo "==== C++20 Preview contract: $item ($compiler) ===="
    "$compiler" -std=c++20 -O2 -DNDEBUG -Wall -Wextra -Werror -pedantic -pthread -I . \
      "apps/studio-native/tests/$item.cpp" -o "$temp_dir/$item"
    "$temp_dir/$item"
  done
  echo "Portable Preview contracts PASS (4/4); native Studio/GPU not verified."
)
# These four CMake contracts are header-only consumers of InputFlow.
# Compile the real test sources without requiring a linked Studio or GPU.
inputflow_contracts() (
  compiler="${CXX:-c++}"
  command -v "$compiler" >/dev/null 2>&1 || { echo "Missing: $compiler" >&2; exit 2; }
  temp_dir="$(mktemp -d)"
  trap 'rm -rf "$temp_dir"' EXIT
  for item in StudioSceneShortcutInputTests StudioSceneEditInputTests \
    StudioSceneNavigationInputTests StudioPreviewInputTests
  do
    echo "==== C++20 InputFlow contract: $item ($compiler) ===="
    "$compiler" -std=c++20 -O2 -DNDEBUG -Wall -Wextra -pedantic -pthread -I . \
      "apps/studio-native/tests/$item.cpp" -o "$temp_dir/$item"
    "$temp_dir/$item"
  done
  echo "Portable InputFlow contracts PASS (4/4); native Studio/GPU not verified."
)
if [[ $# -ne 0 ]]; then
  if [[ $# -eq 1 ]]; then
    case "$1" in
      --preview-only) preview_contracts; exit 0 ;;
      --inputflow-only) inputflow_contracts; exit 0 ;;
    esac
  fi
  echo "Usage: $0 [--preview-only|--inputflow-only]" >&2
  exit 2
fi

for executable in node npm python3 c++; do
  command -v "$executable" >/dev/null 2>&1 || { echo "Missing: $executable" >&2; exit 2; }
done
NODE_MAJOR="$(node -p 'Number(process.versions.node.split(".")[0])')"
if [[ "$NODE_MAJOR" -lt 22 ]]; then
  echo "Node.js 22+ required, found $(node --version)" >&2
  exit 2
fi
echo "==== ImGui boundary ===="
python3 tools/studio/migration_audit.py --strict --json
echo "==== Python Studio tests ===="
python3 -m unittest discover -s tools/studio -p 'test_*.py' -v
echo "==== Pure TypeScript domain tests (no npm install) ===="
(cd apps/studio-web && npm run test:web)
if command -v tsc >/dev/null 2>&1; then
  echo "==== Strict standalone TS type check ===="
  tsc --noEmit --strict --target ES2022 --module ESNext \
    --moduleResolution Bundler --lib ES2022,DOM \
    apps/studio-web/src/dockLayout.ts \
    apps/studio-web/src/nestedDock.ts \
    apps/studio-web/src/propertyLogic.ts \
    apps/studio-web/src/panels/materialSchema.ts \
    apps/studio-web/src/panels/lightingSchema.ts \
    apps/studio-web/src/panels/shaderGraphLayout.ts
else
  echo "Global tsc unavailable, standalone check skipped (Node tests still run)"
fi
TEMP_DIR="$(mktemp -d)"
trap 'rm -rf "$TEMP_DIR"' EXIT
for item in StudioViewportLayoutTests StudioLightingValidationTests \
  StudioMaterialValidationTests StudioShaderGraphValidationTests \
  StudioActorLightingContractTests StudioLightPreviewMathTests
do
  echo "==== C++20 contract: $item ===="
  c++ -std=c++20 -Wall -Wextra -Werror -pedantic -I . \
    "apps/studio-native/tests/$item.cpp" -o "$TEMP_DIR/$item"
  "$TEMP_DIR/$item"
done
preview_contracts
inputflow_contracts
echo "==== C++20 contract: owner history and agent policy ===="
c++ -std=c++20 -Wall -Wextra -Werror -pedantic -I . \
  apps/studio-native/tests/StudioOwnerHistoryTests.cpp engine/core/Fixed.cpp engine/data/Json.cpp engine/pack/Sha256.cpp -o "$TEMP_DIR/StudioOwnerHistoryTests"
"$TEMP_DIR/StudioOwnerHistoryTests"
echo "Headless contracts PASS. macOS Metal / React Vite still require separate builds."
