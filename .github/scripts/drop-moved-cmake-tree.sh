#!/usr/bin/env bash
# Usage: drop-moved-cmake-tree.sh <build dir>
# A kept build tree (own Mac runner) stops configuring once the checkout moves, e.g. after the runner
# is reinstalled elsewhere: CMakeCache.txt still names the old source folder. Remove such a tree so
# the next configure starts clean; a tree of the current checkout is left alone.
set -euo pipefail
dir="$1"
cache="$dir/CMakeCache.txt"
[ -f "$cache" ] || exit 0
home=$(sed -n 's/^CMAKE_HOME_DIRECTORY:INTERNAL=//p' "$cache")
if [ -n "$home" ] && [ "$(cd "$home" 2>/dev/null && pwd -P || true)" != "$(pwd -P)" ]; then
  echo "build tree $dir was configured for another checkout; removing it"
  rm -rf "$dir"
fi
