#!/usr/bin/env bash
# VFX editor 4.1.0 checks (docs/features/vfx-editor-gpu-twin-markup.json): SpectraFX evolution GPU twin on Vulkan and
# GLES (one kernel body, tolerance vs the CPU twin), the existing Vulkan kernel parity, LivePatch fx-entities and the
# entity-effects presenter. Usage: BUILD_ROOT=<configured build tree> bash tests/spectrafx/vfx_twin_markup_check.sh
# The build tree must have the targets built; GPU tests skip (77) without a device. Output hides the build path.
set -euo pipefail
: "${BUILD_ROOT:?set BUILD_ROOT to the build tree}"
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
cd "$BUILD_ROOT"
python3 "$ROOT/tools/compute/check_twin_catalog.py" "$ROOT"
ctest -R '^(compute_gpu_vulkan|compute_gpu_gles|vulkan_backend|livepatch_entity_effects|livepatch_effect|spectrafx_entity_effects|compute_profile)$' \
      -V --output-on-failure 2>&1 | sed "s#$BUILD_ROOT#\$BUILD_ROOT#g" |
  grep -E 'fx particle evolution|spectrafx-cpu-gpu|COMPUTE GPU twins|livepatch fx-entities|spectrafx-entities\]|Test +#|tests passed|tests failed'
