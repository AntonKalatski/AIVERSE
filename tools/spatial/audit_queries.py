#!/usr/bin/env python3
"""Inventory first-party spatial-query candidates; not a semantic completeness proof."""
import argparse
import json
import re
from pathlib import Path
import subprocess
import sys

SCOPES = ("engine", "libraries", "apps", "examples", "sdk", "plugins", "tools", "tests", "skills")
SOURCE_SUFFIXES = {".h", ".hpp", ".hh", ".inl", ".inc", ".c", ".cc", ".cpp",
                   ".cxx", ".m", ".mm", ".metal", ".glsl", ".msl", ".vert",
                   ".frag", ".comp", ".py", ".ts", ".tsx", ".rs", ".lua", ".cmake"}
LEGACY = r"aiverselib/algorithms/(Spatial|Bvh|SpatialTree|AdaptiveSpatial|HierarchicalSpatial)\.h"
CANDIDATES = (
    r"(Spatial(Hash|Grid|Index|Tree|Query)|[Bb][Vv][Hh][248]?|[Qq]uadtree|[Oo]ctree|"
    r"[Ff]rustum|[Rr]ay[Cc]ast|rayQuery|query(AABB|Aabb|Point|Radius|Segment|Nearest|Sphere)|"
    r"[Bb]road[Pp]hase|bucketsAround|Morton|visibleAABB|visibleSphere)"
)
SELF = "tools/spatial/audit_queries.py"


def scan(root, pattern):
    # git grep searches tracked working-tree files; untracked files are not
    # audited until staged. NUL separates path/line fields, even with spaces.
    result = subprocess.run(
        ["git", "grep", "-n", "-I", "-z", "-E", pattern, "--", *SCOPES],
        cwd=root, capture_output=True, check=False,
    )
    if result.returncode not in (0, 1):
        raise RuntimeError("git grep failed; run in a complete Git checkout")
    rows = []
    for line in result.stdout.splitlines():
        fields = line.split(b"\0", 2)
        if len(fields) != 3:
            raise RuntimeError("unexpected git grep output")
        path, number, snippet = (v.decode("utf-8", errors="replace") for v in fields)
        if path == SELF:
            continue
        file = Path(path)
        if file.suffix not in SOURCE_SUFFIXES and file.name != "CMakeLists.txt" and not (
            path in ("libraries/catalog.json", "skills/catalog.json")
        ):
            continue
        tokens = sorted({match.group(0) for match in re.finditer(pattern, snippet)})
        rows.append({"path": path, "line": int(number), "tokens": tokens})
    return rows


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=Path, default=Path(__file__).resolve().parents[2])
    parser.add_argument("--json", action="store_true", help="machine-readable inventory")
    parser.add_argument("--check-legacy-includes", action="store_true",
                        help="fail if tracked code or package metadata references removed includes")
    args = parser.parse_args()
    try:
        legacy = scan(args.root, LEGACY)
        candidates = [] if args.check_legacy_includes else scan(args.root, CANDIDATES)
    except (OSError, RuntimeError, ValueError) as exc:
        # Keep output free of machine-local checkout paths.
        print("SPATIUM audit failed: " + type(exc).__name__, file=sys.stderr)
        return 2
    if args.json:
        print(json.dumps({"legacy": legacy, "candidates": candidates}, indent=2))
    else:
        for kind, rows in (("legacy", legacy), ("candidate", candidates)):
            for row in rows:
                print(f"{kind}: {row['path']}:{row['line']}: " + ", ".join(row["tokens"]))
        print(f"SPATIUM audit: {len(legacy)} legacy references, {len(candidates)} candidate matches")
    return int(args.check_legacy_includes and bool(legacy))


if __name__ == "__main__":
    sys.exit(main())
