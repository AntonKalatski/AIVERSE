#!/usr/bin/env bash
# Resume the native GameCore module parity acceptance in an existing Mac worktree.
# Usage: bash tools/gamecore-parity-mac.sh /absolute/path/to/acceptance-root
set -euo pipefail

ROOT="${1:?Pass the existing acceptance root containing src, templates and fixture}"
if [[ "$ROOT" != /* || ! -d "$ROOT/src" || ! -f "$ROOT/fixture/game.json" || ! -f "$ROOT/templates/skirmish/game.json" ]]; then
    echo "Missing existing acceptance worktree, fixture or templates: $ROOT" >&2
    exit 1
fi
cd "$ROOT/src"
BUILD="$ROOT/build-xcode"
exec > >(tee -a "$ROOT/acceptance.log") 2>&1
git rev-parse HEAD
INDEX=$(python3 -c 'import json,sys; print(len(json.load(open(sys.argv[1]))["maps"])-1)' "$ROOT/fixture/game.json")
# Match Xcode's narrowing diagnostic in the fast native fixture preflight.
# Catch parser/fixture regressions before running the larger build.
c++ -std=c++20 -Wall -Wextra -Werror -Wshorten-64-to-32 -I. \
    tools/gamecore_human_fixture.cpp engine/data/Json.cpp engine/core/Fixed.cpp \
    -o "$ROOT/fixture-tool"
python3 tests/build/gamecore_human_fixture_test.py "$ROOT/fixture-tool"
JOBS="${AIVERSE_BUILD_JOBS:-16}"
MODULES=(PROGRESSION ACTOR_SYSTEMS VOXEL_SYSTEMS DIRECT_CONTROL RAID DRIVING USER_SCRIPTS COMPUTER_PLAYER)
FULL=()
MINIMAL=()
for MODULE in "${MODULES[@]}"; do
    FULL+=("-DAIVERSE_GAME_WITH_${MODULE}=ON")
    MINIMAL+=("-DAIVERSE_GAME_WITH_${MODULE}=OFF")
done

# Explicitly restore the baseline options so rerunning after a partial minimal
# build cannot silently compare two minimal executables.
cmake -S . -B "$BUILD" -G Xcode \
    -DCMAKE_OSX_ARCHITECTURES=arm64 \
    "-DAIVERSE_TEMPLATES_DIR=$ROOT/templates" \
    -DAIVERSE_BUILD_EDITOR=OFF \
    -DAIVERSE_BUILD_STUDIO_HTML5=OFF \
    -DAIVERSE_BUILD_TOOLS=OFF \
    -DAIVERSE_BUILD_TESTS=OFF \
    -DAIVERSE_BUILD_HEADLESS=OFF \
    -DAIVERSE_BUILD_SERVER=OFF \
    -DAIVERSE_BUILD_GAMECORE_MODULE_PARITY=ON \
    -DCMAKE_COMPILE_WARNING_AS_ERROR=ON "${FULL[@]}"

build() {
    cmake --build "$BUILD" --config Release --parallel "$JOBS" \
        --target aiverse_gamecore_module_parity -- -quiet
}
build
cp "$BUILD/Release/aiverse_gamecore_module_parity" "$ROOT/full-parity"
"$ROOT/full-parity" "$ROOT/fixture" "$INDEX" "$ROOT/parity-full" full

cmake -S . -B "$BUILD" "${MINIMAL[@]}"
build
"$BUILD/Release/aiverse_gamecore_module_parity" "$ROOT/fixture" "$INDEX" \
    "$ROOT/parity-minimal" minimal "$ROOT/parity-full"
"$ROOT/full-parity" "$ROOT/fixture" "$INDEX" \
    "$ROOT/parity-full" full "$ROOT/parity-minimal"
for FILE in checkpoint.bin final.bin match.rpl; do
    cmp "$ROOT/parity-full/$FILE" "$ROOT/parity-minimal/$FILE"
done
echo "GAMECORE PARITY PASS"
echo "Log: $ROOT/acceptance.log"
