#!/usr/bin/env bash
# Build and package the macOS engine (Studio + tools) for a release (release-site §8).
#
#   tools/release/build_engine_mac.sh [--arch universal|arm64] [--build-dir DIR] [--out DIR]
#
# The binaries are universal (arm64 + x86_64) by default, so the package runs natively on Apple Silicon
# and on Intel Macs. The architectures are always passed explicitly: a cmake that runs under Rosetta
# (an x86_64 Homebrew install) would otherwise configure an x86_64-only build, which is what the 4.0.0
# package was. tools/release/package_engine.py refuses binaries without the requested slices and any
# binary that still holds a local path (the build uses AIVERSE_PORTABLE_PATHS).
#
# Build tree: --build-dir, else build/release-macos-<arch> in the checkout on CI (the own runner keeps
# its workspace on the build volume), else $BUILD_ROOT/release-macos-<arch> on the build volume
# (tools/env/build_volume.sh). There is no fallback to internal storage. The zip goes to --out
# (default build/dist); the script prints its path last.
set -euo pipefail

ARCH=universal
BUILD_DIR=""
OUT=""
while [[ $# -gt 0 ]]; do
    case "$1" in
        --arch) ARCH="$2"; shift 2 ;;
        --build-dir) BUILD_DIR="$2"; shift 2 ;;
        --out) OUT="$2"; shift 2 ;;
        -h|--help) sed -n '2,16p' "$0"; exit 0 ;;
        *) echo "unknown argument: $1" >&2; exit 2 ;;
    esac
done
case "$ARCH" in
    universal) OSX_ARCHS="arm64;x86_64" ;;
    arm64) OSX_ARCHS="arm64" ;;
    *) echo "--arch must be universal or arm64" >&2; exit 2 ;;
esac
[[ "$(uname -s)" == Darwin ]] || { echo "build_engine_mac.sh runs on macOS" >&2; exit 2; }

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
cd "$ROOT"
if [[ -z "$BUILD_DIR" ]]; then
    if [[ "${CI:-}" == true ]]; then
        BUILD_DIR="build/release-macos-$ARCH"
    else
        # shellcheck source=../env/build_volume.sh
        source tools/env/build_volume.sh
        VOLUME="$(aiverse_build_volume)" || { echo "no build volume: set BUILD_VOLUME (docs/agents/contracts/build-testing.md)" >&2; exit 1; }
        [[ -d "$VOLUME" && -w "$VOLUME" ]] || { echo "the build volume is not mounted or not writable" >&2; exit 1; }
        BUILD_DIR="${BUILD_ROOT:-$VOLUME/AIVERSE-builds}/release-macos-$ARCH"
    fi
fi
OUT="${OUT:-build/dist}"

# Information only: the explicit CMAKE_OSX_ARCHITECTURES makes the cmake binary's own CPU irrelevant.
if [[ "$(sysctl -n hw.optional.arm64 2>/dev/null || echo 0)" == 1 ]] && file -b "$(command -v cmake)" | grep -q x86_64 \
   && ! file -b "$(command -v cmake)" | grep -q arm64; then
    echo "note: cmake is an x86_64 build running under Rosetta; the architectures are set explicitly ($OSX_ARCHS)"
fi

echo "== Studio HTML5 frontend"
(cd apps/studio-web && npm install --no-audit --no-fund && npm run build)

GENERATOR="Unix Makefiles"
command -v ninja >/dev/null 2>&1 && GENERATOR=Ninja
if [[ -f "$BUILD_DIR/CMakeCache.txt" ]] && ! grep -q "^CMAKE_GENERATOR:INTERNAL=$GENERATOR$" "$BUILD_DIR/CMakeCache.txt"; then
    GENERATOR="$(sed -n 's/^CMAKE_GENERATOR:INTERNAL=//p' "$BUILD_DIR/CMakeCache.txt")"   # keep the tree's generator
fi

echo "== Configure ($ARCH, $GENERATOR)"
# Homebrew prefixes are ignored: their libraries are single-architecture and would break the universal link.
cmake -S . -B "$BUILD_DIR" -G "$GENERATOR" -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_OSX_ARCHITECTURES="$OSX_ARCHS" -DCMAKE_OSX_DEPLOYMENT_TARGET=11.0 \
    -DCMAKE_IGNORE_PREFIX_PATH="/usr/local;/opt/homebrew" \
    -DAIVERSE_PORTABLE_PATHS=ON -DAIVERSE_BUILD_TESTS=OFF -DAIVERSE_BUILD_EDITOR=OFF \
    -DAIVERSE_BUILD_STUDIO_HTML5=ON -DAIVERSE_BUILD_TOOLS=ON -DAIVERSE_FETCH_TEMPLATES=OFF

echo "== Build"
JOBS="${CMAKE_BUILD_PARALLEL_LEVEL:-$(sysctl -n hw.ncpu)}"
cmake --build "$BUILD_DIR" --config Release --parallel "$JOBS" \
    --target aiverse_studio aiversemcp aiversebuild aiverse_headless aiverse_client assetpipe

# Ad-hoc signature over each finished bundle (the build copies files into them after the linker signed the
# executables). A Developer ID identity can be given in AIVERSE_CODESIGN_IDENTITY.
IDENTITY="${AIVERSE_CODESIGN_IDENTITY:--}"
for app in "$BUILD_DIR/apps/studio-native/AiverseStudioHTML5.app" "$BUILD_DIR/AiverseGame.app"; do
    [[ -d "$app" ]] || continue
    if [[ "$IDENTITY" == - ]]; then
        codesign --force --deep --sign - "$app"
    else
        codesign --force --deep --options runtime --timestamp --sign "$IDENTITY" "$app"
    fi
done

echo "== Package"
python3 tools/release/package_engine.py --platform macos --bin "$BUILD_DIR" --mac-arch "$ARCH" --out "$OUT"
