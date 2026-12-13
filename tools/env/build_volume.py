"""Resolve the external build volume for local Mac builds without naming it in the repository.

Same order as tools/env/build_volume.sh: $BUILD_VOLUME, then the first line of
${XDG_CONFIG_HOME:-~/.config}/aiverse/build-volume, then the only mounted volume under
${AIVERSE_VOLUMES_ROOT:-/Volumes} that holds AIVERSE-builds/. Returns None when nothing matches;
there is never a fallback to internal storage.
"""
import os
from pathlib import Path


def build_volume():
    env = os.environ.get("BUILD_VOLUME")
    if env:
        return Path(env)
    config = Path(os.environ.get("XDG_CONFIG_HOME") or Path.home() / ".config") / "aiverse" / "build-volume"
    if config.is_file():
        lines = config.read_text(encoding="utf-8").splitlines()
        if lines and lines[0].strip():
            return Path(os.path.expanduser(lines[0].strip()))
    root = Path(os.environ.get("AIVERSE_VOLUMES_ROOT", "/Volumes"))
    if not root.is_dir():
        return None
    found = [v for v in sorted(root.iterdir()) if (v / "AIVERSE-builds").is_dir() and os.path.ismount(v)]
    return found[0] if len(found) == 1 else None


def require_build_volume(parser=None):
    """build_volume() or a clear error naming the variable to set."""
    volume = build_volume()
    if volume is None or not volume.is_dir() or not os.access(volume, os.W_OK):
        message = ("External build volume not found or not writable: set BUILD_VOLUME, or write its path "
                   "to ~/.config/aiverse/build-volume (no internal-disk fallback)")
        if parser is not None:
            parser.error(message)
        raise SystemExit(message)
    return volume


if __name__ == "__main__":
    v = build_volume()
    if v is None:
        raise SystemExit(1)
    print(v)
