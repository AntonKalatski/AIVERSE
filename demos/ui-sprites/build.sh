#!/usr/bin/env bash
# Package the self-contained WebAssembly builder for the site's verified demo root.
set -euo pipefail
cd "$(dirname "$0")/../.."
mkdir -p "${1:?Pass the external demo root}"
root=$(cd "$1" && pwd)
out="$root/ui-sprites"
mkdir -p "$out"
bash examples/ui-sprites/build.sh "$root/ui-sprites-intermediate"
cp "$root/ui-sprites-intermediate/generator.html" "$out/index.html"
cmake "-DAIVERSE_NOTICE_ROOT=$PWD" "-DAIVERSE_NOTICE_OUTPUT=$out/THIRD_PARTY_NOTICES.txt" -P platform/cmake/GenerateNotices.cmake
