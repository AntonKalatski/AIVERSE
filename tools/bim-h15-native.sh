#!/usr/bin/env bash
# Focused H15 native acceptance. Existing build tree only; no git changes.
# BUILD_ROOT must already exist, on the designated external build volume on Mac.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
: "${BUILD_ROOT:?Set BUILD_ROOT to an existing external build directory}"
test -d "$BUILD_ROOT" || { echo "External build directory unavailable" >&2; exit 1; }
if [[ "$(uname -s)" == Darwin ]]; then
    : "${BUILD_VOLUME:?Set BUILD_VOLUME to the designated external build volume}"
    python3 - "$BUILD_VOLUME" "$BUILD_ROOT" <<'PY'
from pathlib import Path
import sys
volume, build = (Path(p).resolve(strict=True) for p in sys.argv[1:])
if not volume.is_dir() or not volume.is_mount() or not build.is_dir() or volume not in build.parents:
    raise SystemExit("Build directory must be inside the mounted external volume")
PY
fi

cmake -S "$ROOT" -B "$BUILD_ROOT" \
    -DCMAKE_BUILD_TYPE=Debug -DAIVERSE_BUILD_TESTS=ON \
    -DAIVERSE_ENABLE_PHYSICS=ON -DAIVERSE_BUILD_PHYSICS_DEMO=OFF \
    -DAIVERSE_BUILD_EDITOR=OFF -DAIVERSE_BUILD_STUDIO_HTML5=OFF \
    -DAIVERSE_BUILD_TOOLS=OFF -DAIVERSE_BUILD_CLIENT=OFF \
    -DAIVERSE_BUILD_HEADLESS=OFF -DAIVERSE_BUILD_SERVER=OFF \
    -DAIVERSE_FETCH_TEMPLATES=OFF

cmake --build "$BUILD_ROOT" --config Debug --parallel "${BUILD_JOBS:-4}" --target \
    aiverse_static_box_batch_test aiverse_static_box_bindings_test \
    aiverse_static_box_persistence_test aiverse_static_box_registry_test \
    aiverse_static_box_scene_test aiverse_static_box_ecs_test \
    aiverse_static_box_simulation_test aiverse_static_box_orientation_test \
    aiverse_static_box_oriented_scene_test aiverse_building_lift_authored_test \
    aiverse_building_structure_graph_tests aiverse_building_lift_authored_collision_test \
    aiverse_building_lift_authored_ecs_test aiverse_spatial_box_batch_test \
    aiverse_building_authored_world_test

ctest --test-dir "$BUILD_ROOT" -C Debug --no-tests=error --output-on-failure \
    -R '^(static_box_(batch|bindings|persistence|registry|scene|ecs|simulation|orientation|oriented_scene)|building_lift_authored|library_building_structure_graph|building_lift_authored_collision|building_lift_authored_ecs|spatial_box_batch|building_authored_world)$'

(cd "$ROOT/tools/importers/bim" &&
    python3 -m unittest -v test_lift_shaft test_lift_cabin test_lift_doors test_lift_motion_layout)

# Optional separate checkout, never implicit dependency pin or plugin install.
if [[ -n "${HOSPITAL_ROOT:-}" ]]; then
    test -f "$HOSPITAL_ROOT/tools/bim_lift_native_acceptance.py" || {
        echo "Compatible Hospital SDK checkout unavailable" >&2; exit 1;
    }
    work="$(mktemp -d "$BUILD_ROOT/hospital-bim-acceptance.XXXXXX")"
    trap 'rm -rf -- "$work"' EXIT
    engine_bim="$ROOT/tools/importers/bim"
    AIVERSE_BIM_DIR="$engine_bim" python3 "$HOSPITAL_ROOT/tests/bim_lift_motion_preview.py"
    python3 "$HOSPITAL_ROOT/tools/bim_lift_motion_preview.py" \
        "$HOSPITAL_ROOT/examples/bim-lift-doors.json" "$work/lift-runtime.zip" \
        --engine-bim-dir "$engine_bim" --runtime-bundle
    native="$BUILD_ROOT/aiverse_building_authored_world_test"
    if [[ ! -x "$native" && -x "$BUILD_ROOT/Debug/aiverse_building_authored_world_test" ]]; then
        native="$BUILD_ROOT/Debug/aiverse_building_authored_world_test"
    fi
    python3 "$HOSPITAL_ROOT/tools/bim_lift_native_acceptance.py" "$work/lift-runtime.zip" \
        --native-test "$native" --work-dir "$work"
else
    echo "Hospital SDK cross-repository acceptance not requested (set HOSPITAL_ROOT)."
fi
echo "Requested H15 native acceptance checks completed successfully."
