#!/usr/bin/env bash
# Host checks of the WebGPU web backend (docs/webgpu.md): WGSL pack reader, project web graphics settings,
# Studio card logic. Browser checks (tools/webgpu/smoke.mjs, record_misses.mjs, compute-gpu-web.html) need a web build.
set -euo pipefail
out="${TMPDIR:-/tmp}"
c++ -std=c++20 -Wall -Wextra -Werror -I. tests/webgpu/wgsl_pack_test.cpp -o "$out/aiverse_wgsl_pack_test"
"$out/aiverse_wgsl_pack_test"
c++ -std=c++20 -Wall -Wextra -Werror -I. tests/webgpu/web_graphics_settings.cpp engine/data/Json.cpp engine/core/Fixed.cpp -o "$out/aiverse_web_graphics_settings"
"$out/aiverse_web_graphics_settings"
(cd apps/studio-web && node --experimental-strip-types --test tests/buildWebGraphics.test.mjs)
