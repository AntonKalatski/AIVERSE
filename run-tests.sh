#!/usr/bin/env bash
# AIVERSE: one entry point for all registered tests.
# Usage: ./run-tests.sh [--quick] [--jobs N] [--build-dir DIR]
# Keep compatible with macOS's default Bash 3.2.
set -Eeuo pipefail

ROOT="$(cd "$(dirname "$0")" && pwd -P)"
BUILD_DIR="$ROOT/build/all-tests"
LOCAL_MAC=0
# The external build volume is never named in the repository (AGENTS.md path privacy).
# Same order as tools/env/build_volume.sh (kept inline: tests copy this file alone):
# $BUILD_VOLUME, the first line of ~/.config/aiverse/build-volume, else the only mounted
# volume under /Volumes that holds AIVERSE-builds/.
resolve_build_volume() {
    local v cfg found="" count=0 root="${AIVERSE_VOLUMES_ROOT:-/Volumes}"
    if [[ -n "${BUILD_VOLUME:-}" ]]; then printf '%s\n' "$BUILD_VOLUME"; return 0; fi
    cfg="${XDG_CONFIG_HOME:-$HOME/.config}/aiverse/build-volume"
    if [[ -f "$cfg" ]]; then
        IFS= read -r v < "$cfg" || true
        v="${v/#\~/$HOME}"
        if [[ -n "$v" ]]; then printf '%s\n' "$v"; return 0; fi
    fi
    [[ -d "$root" ]] || return 1
    for v in "$root"/*; do
        [[ -d "$v/AIVERSE-builds" ]] || continue
        mount | grep -F " on $v (" >/dev/null 2>&1 || continue
        found="$v"; count=$((count + 1))
    done
    [[ $count -eq 1 ]] || return 1
    printf '%s\n' "$found"
}
VOLUME=""
# Hosted CI has no user's external drive. Local macOS must never silently
# fall back to internal storage, including an explicit --build-dir.
if [[ "$(uname -s)" == Darwin && "${GITHUB_ACTIONS:-}" != true ]]; then
    LOCAL_MAC=1
    VOLUME="$(resolve_build_volume || true)"
    BUILD_DIR="${VOLUME:-/nonexistent-build-volume}/AIVERSE-builds/$(basename "$ROOT")/all-tests"
fi
JOBS=4
CTEST_JOBS=2
# Debug info of the test build (CMake AIVERSE_DEBUG_INFO): "lines" keeps file:line backtraces and
# needs much less compiler memory than full -g; --debug-info full for stepping through tests in a debugger.
DEBUG_INFO=lines
RUN_EXTRA=1
SKIP_BUILD=0
CTEST_FILTER=""
MANIFEST="$ROOT/tests/extra-test-suites.txt"

usage() {
    cat <<'HELP'
AIVERSE complete test runner (from any directory)
  ./run-tests.sh                  Configure, build, run all CTest + extra suites
  ./run-tests.sh --quick          Configure, build and run all CTest only
  ./run-tests.sh --no-build       Reuse previously configured/built binaries
  ./run-tests.sh --filter REGEX   Only matching CTest (extra suites skipped)
  ./run-tests.sh --build-dir DIR  Choose build directory (local Mac: $BUILD_VOLUME/AIVERSE-builds/<worktree>/all-tests; otherwise build/all-tests)
  ./run-tests.sh --jobs N         Build parallelism (default: 4)
  ./run-tests.sh --debug-info L   lines (default) | full | limited | none: debug info of the test build
  ./run-tests.sh --ctest-jobs N   CTest parallelism (default: 2)
  ./run-tests.sh --help           This help

Every add_test() in CMake is discovered automatically. Standalone tests must
be listed in tests/extra-test-suites.txt. A failure exits nonzero; full logs
and a summary are written to <build-dir>/test-reports/<timestamp>/.
HELP
}

die() {
    printf 'ERROR: %s\n' "$*" >&2
    exit 2
}

while (( $# > 0 )); do
    case "$1" in
        --help|-h) usage; exit 0 ;;
        --quick) RUN_EXTRA=0; shift ;;
        --full) RUN_EXTRA=1; shift ;;
        --no-build) SKIP_BUILD=1; shift ;;
        --filter)
            (( $# >= 2 )) || die "--filter needs a CTest regex"
            CTEST_FILTER="$2"; RUN_EXTRA=0; shift 2 ;;
        --build-dir)
            (( $# >= 2 )) || die "--build-dir needs a path"
            BUILD_DIR="$2"; shift 2 ;;
        --jobs)
            (( $# >= 2 )) || die "--jobs needs a number"
            JOBS="$2"; shift 2 ;;
        --debug-info)
            (( $# >= 2 )) || die "--debug-info needs lines, full, limited or none"
            DEBUG_INFO="$2"; shift 2 ;;
        --ctest-jobs)
            (( $# >= 2 )) || die "--ctest-jobs needs a number"
            CTEST_JOBS="$2"; shift 2 ;;
        *) die "Unknown option: $1 (try --help)" ;;
    esac
done

[[ "$JOBS" =~ ^[1-9][0-9]*$ ]] || die "--jobs must be positive"
case "$DEBUG_INFO" in lines|full|limited|none) ;; *) die "--debug-info must be lines, full, limited or none" ;; esac
[[ "$CTEST_JOBS" =~ ^[1-9][0-9]*$ ]] || die "--ctest-jobs must be positive"
[[ -n "$BUILD_DIR" ]] || die "--build-dir cannot be empty"
case "$BUILD_DIR" in
    /*) ;;
    *) BUILD_DIR="$ROOT/$BUILD_DIR" ;;
esac

if (( LOCAL_MAC )); then
    # A leftover directory under /Volumes is not a mounted external disk.
    [[ -n "$VOLUME" && -d "$VOLUME" && -w "$VOLUME" ]] &&
        mount | grep -F " on $VOLUME (" >/dev/null ||
        die "Build volume is not mounted and writable (set BUILD_VOLUME or ~/.config/aiverse/build-volume)"
    volume_real="$(cd "$VOLUME" && pwd -P)"
    case "$BUILD_DIR/" in
        */../*|*/./*) die "Use a normalized Mac build path: $BUILD_DIR" ;;
    esac
    # Resolve the nearest existing parent before creating anything. Reject
    # local paths, including symlinks that escape the external drive.
    parent="$BUILD_DIR"
    while [[ ! -e "$parent" && ! -L "$parent" ]]; do
        parent="$(dirname "$parent")"
    done
    parent_real="$(cd "$parent" && pwd -P)" ||
        die "Cannot resolve build directory: $parent"
    case "$parent_real/" in
        "$volume_real/"*) ;;
        *) die "Mac build directory must be on the build volume: $BUILD_DIR" ;;
    esac
    mkdir -p "$BUILD_DIR" || die "Cannot create build directory: $BUILD_DIR"
    build_real="$(cd "$BUILD_DIR" && pwd -P)"
    case "$build_real/" in
        "$volume_real/"*) ;;
        *) die "Mac build directory resolves outside the build volume: $BUILD_DIR" ;;
    esac
    # Keep the caller's path for CMake cache compatibility.
    tmp="$build_real/tmp"
    [[ ! -L "$tmp" ]] || die "Build temporary directory must not be a symlink: $tmp"
    mkdir -p "$tmp" || die "Cannot create the build-volume temporary directory"
    export TMPDIR="$tmp/"
fi

# Test windows open without taking keyboard focus from the person at this computer (engine/platform/WindowPresence.h);
# the CMake test registrations set it for every test as well; direct launches here honour AIVERSE_NO_FOCUS=0.
export AIVERSE_NO_FOCUS="${AIVERSE_NO_FOCUS:-1}"

command -v ctest >/dev/null 2>&1 || die "ctest is missing: install CMake"
if (( ! SKIP_BUILD )); then
    command -v cmake >/dev/null 2>&1 || die "cmake is missing"
else
    [[ -f "$BUILD_DIR/CMakeCache.txt" ]] || die "No configured build in $BUILD_DIR"
    # An optimized CMake test build typically defines NDEBUG, hiding asserts.
    if ! grep -Eq '^CMAKE_BUILD_TYPE:[^=]*=Debug$' "$BUILD_DIR/CMakeCache.txt" &&
       ! grep -Eq '^CMAKE_CONFIGURATION_TYPES:[^=]*=([^;]*;)*Debug(;|$)' "$BUILD_DIR/CMakeCache.txt"; then
        die "--no-build requires a Debug CMake cache (asserts enabled); rerun without --no-build"
    fi
fi

LOG_DIR="$BUILD_DIR/test-reports/$(date -u +%Y%m%d-%H%M%S)-$$"
mkdir -p "$LOG_DIR"
SUMMARY="$LOG_DIR/summary.txt"
: > "$SUMMARY"
FAILED=()
PASSED=()

if command -v git >/dev/null 2>&1; then
    HEAD_SHA="$(git -C "$ROOT" rev-parse --short HEAD 2>/dev/null || true)"
else
    HEAD_SHA="unknown"
fi
printf 'AIVERSE tests | commit=%s | build=%s | report=%s\n' "$HEAD_SHA" "$BUILD_DIR" "$LOG_DIR" | tee -a "$SUMMARY"

stage() {
    local name="$1"
    shift
    local logfile="$LOG_DIR/$name.log"
    printf '\n========== %s ==========\n' "$name"
    printf 'Command:'
    printf ' %q' "$@"
    printf '\n'
    if (cd "$ROOT" && "$@") 2>&1 | tee "$logfile"; then
        printf 'PASS %s\n' "$name" | tee -a "$SUMMARY"
        PASSED+=("$name")
        return 0
    else
        local rc=$?
        printf 'FAIL %s (exit %s)\n' "$name" "$rc" | tee -a "$SUMMARY"
        FAILED+=("$name")
        return "$rc"
    fi
}

if (( ! SKIP_BUILD )); then
    # A dedicated build with all desktop test dependencies enabled.
    # Building the default target also produces test executables, preventing
    # CTest "Not Run" from missing binaries after an incomplete target build.
    if ! stage configure cmake -S "$ROOT" -B "$BUILD_DIR" \
        -DCMAKE_BUILD_TYPE=Debug \
        -DAIVERSE_BUILD_TESTS=ON \
        -DAIVERSE_BUILD_EDITOR=OFF \
        -DAIVERSE_BUILD_TOOLS=ON \
        -DAIVERSE_BUILD_HEADLESS=ON \
        -DAIVERSE_BUILD_SERVER=ON \
        -DAIVERSE_BUILD_CLIENT=OFF \
        "-DAIVERSE_DEBUG_INFO=$DEBUG_INFO"; then
        printf '\nConfigure failed; tests were NOT RUN. See %s/configure.log\n' "$LOG_DIR" >&2
        exit 1
    fi
    if ! stage build cmake --build "$BUILD_DIR" --config Debug --parallel "$JOBS"; then
        printf '\nBuild failed; tests were NOT RUN. First compiler errors:\n' >&2
        grep -n -m 12 -E 'error:|fatal error:|Undefined symbols|undefined reference|FAILED:|ld: ' \
            "$LOG_DIR/build.log" >&2 || true
        printf 'Full log: %s/build.log\n' "$LOG_DIR" >&2
        exit 1
    fi
fi

# ctest names the configuration -C / --build-config; ctest 4 rejects the --config spelling of cmake --build.
if [[ -n "$CTEST_FILTER" ]]; then
    stage ctest ctest --test-dir "$BUILD_DIR" --build-config Debug \
        --no-tests=error --output-on-failure --parallel "$CTEST_JOBS" \
        --output-junit "$LOG_DIR/ctest.xml" -R "$CTEST_FILTER" || true
else
    stage ctest ctest --test-dir "$BUILD_DIR" --build-config Debug \
        --no-tests=error --output-on-failure --parallel "$CTEST_JOBS" \
        --output-junit "$LOG_DIR/ctest.xml" || true
fi

if (( RUN_EXTRA )); then
    [[ -f "$MANIFEST" ]] || die "Missing extra suite registry: $MANIFEST"
    suite_count=0
    while IFS='|' read -r name runner relative args || [[ -n "$name" ]]; do
        # Bash read strips LF but preserves a terminal CR from a CRLF manifest.
        # Strip it before interpreting optional script arguments.
        args="${args%$'\r'}"
        case "$name" in ""|\#*) continue ;; esac
        if ! [[ "$name" =~ ^[a-zA-Z0-9][a-zA-Z0-9_-]*$ ]]; then
            die "Invalid suite name in $MANIFEST: $name"
        fi
        if [[ "$relative" == /* || "$relative" == *..* || ! -f "$ROOT/$relative" ]]; then
            die "Invalid or absent suite script: $relative"
        fi
        case "$runner" in
            bash|python3) ;;
            *) die "Unsupported suite runner for $name: $runner" ;;
        esac
        case "$args" in *'|'*) die "Extra pipe in suite $name" ;; esac
        if [[ "$runner" == python3 && -s "$BUILD_DIR/test-python.txt" ]]; then
            IFS= read -r runner < "$BUILD_DIR/test-python.txt"
        fi
        suite_count=$((suite_count + 1))
        suite_args=()
        if [[ -n "$args" ]]; then
            read -r -a suite_args <<< "$args"
        fi
        # ${arr[@]+...}: an empty array under set -u is an error on bash < 4.4 (macOS /bin/bash 3.2).
        # </dev/null: the loop reads the manifest on stdin; a suite must not consume it.
        stage "extra-$name" "$runner" "$ROOT/$relative" ${suite_args[@]+"${suite_args[@]}"} </dev/null || true
    done < "$MANIFEST"
    if (( suite_count == 0 )); then
        printf 'ERROR: no extra suites registered\n' | tee -a "$SUMMARY" >&2
        FAILED+=("extra-empty-registry")
    fi
fi

printf '\n========== SUMMARY ==========\n' | tee -a "$SUMMARY"
printf 'Passed stages: %s | Failed stages: %s\n' "${#PASSED[@]}" "${#FAILED[@]}" | tee -a "$SUMMARY"
printf 'Logs: %s\n' "$LOG_DIR" | tee -a "$SUMMARY"
if (( ${#FAILED[@]} )); then
    printf 'Failed: %s\n' "${FAILED[*]}" | tee -a "$SUMMARY" >&2
    exit 1
fi
printf 'PASS: all selected test stages\n' | tee -a "$SUMMARY"
