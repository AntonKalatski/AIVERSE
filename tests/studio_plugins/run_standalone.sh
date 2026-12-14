#!/usr/bin/env bash
# Builds and runs the Studio plugin loader test without CMake (Linux/macOS, C++20 compiler).
# CTest runs the same test as studio_plugin_loader against the real editor core.
set -euo pipefail
root="$(cd "$(dirname "$0")/../.." && pwd)"
out="$(mktemp -d)"
trap 'rm -rf "$out"' EXIT
cxx="${CXX:-c++}"
ext=so; [ "$(uname)" = Darwin ] && ext=dylib
"$cxx" -std=c++20 -shared -fPIC -DAIVERSE_FAKE_DEPENDENT=0 "$root/tests/studio_plugins/fake_modules.cpp" -o "$out/base.$ext"
"$cxx" -std=c++20 -shared -fPIC -DAIVERSE_FAKE_DEPENDENT=1 "$root/tests/studio_plugins/fake_modules.cpp" -o "$out/dependent.$ext"
"$cxx" -std=c++20 ${CXXFLAGS:-} -I"$root" -I"$root/apps/editor/core" -I"$root/engine" -I"$root/libraries/include" \
  "$root/tests/studio_plugins/loader_test.cpp" "$root/apps/editor/core/StudioPlugin.cpp" "$root/engine/data/Json.cpp" \
  "$root/engine/pack/Sha256.cpp" "$root/engine/core/Fixed.cpp" "$root/tests/studio_plugins/standalone_stubs.cpp" \
  ${LDLIBS:--ldl} -o "$out/loader_test"
"$out/loader_test" "$out/base.$ext" "$out/dependent.$ext" > "$out/log.txt" 2>&1 || { cat "$out/log.txt"; exit 1; }
tail -1 "$out/log.txt"
"$cxx" -std=c++20 ${CXXFLAGS:-} -I"$root" -I"$root/engine" "$root/tests/studio_plugins/op_calls_test.cpp" \
  "$root/engine/data/Json.cpp" "$root/engine/core/Fixed.cpp" -o "$out/op_calls_test"
"$cxx" -std=c++20 ${CXXFLAGS:-} -I"$root" "$root/tests/studio_plugins/frame_policy_test.cpp" -o "$out/frame_policy_test"
"$out/frame_policy_test"
"$out/op_calls_test"
python3 "$root/tests/studio_plugins/bundle_tools.py"
