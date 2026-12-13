# shellcheck shell=bash
# Resolve the external build volume for local Mac builds without naming it in the repository
# (AGENTS.md: local path privacy). Source this file, then call aiverse_build_volume.
#
# Order:
#   1. $BUILD_VOLUME
#   2. the first line of ${XDG_CONFIG_HOME:-$HOME/.config}/aiverse/build-volume
#   3. the only mounted volume under ${AIVERSE_VOLUMES_ROOT:-/Volumes} that holds AIVERSE-builds/
# Prints the path and returns 0, or prints nothing and returns 1. Callers still check that the
# result is a writable directory; there is never a fallback to internal storage.
aiverse_build_volume() {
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
