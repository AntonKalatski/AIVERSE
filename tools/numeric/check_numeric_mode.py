#!/usr/bin/env python3
"""Fixed point is optional (owner rule 2026-12-12; CTest numeric_mode_debt).

Code written against the simulation scalar Real compiles in both numeric modes (deterministic: Real = Fixed,
float: Real = FloatReal). Code that reaches into the Q47.16 representation does not: Fixed::raw, Fixed::fromRaw,
Fixed::kFracBits and Fixed::kOne exist only on Fixed. This check counts those uses per file outside the owner of the
representation (engine/core/Fixed*.h/.cpp, FixedMath*, the Archive/Hasher codecs, and the fixed-point shader helpers
engine/compute/GpuFixedPoint.h, which are the deterministic mode by definition).

Known debt is recorded per file in tools/numeric/numeric_mode_debt.json. A file not listed, or a count above its
limit, fails: new code uses Real, bits() for hashing and Real::fromRatio / toDouble at boundaries; a value that must
stay deterministic in every mode names Fixed and has no debt only if it avoids the representation too. A limit above
the real count also fails, so the debt only shrinks: after a migration run `check_numeric_mode.py --lower`.
A `.raw` that belongs to another type (byte buffers etc.) is counted too; prefer renaming such a field.

Usage: check_numeric_mode.py [REPO_ROOT] [--lower] [--write-baseline]"""
import json
import os
import re
import sys

args = [a for a in sys.argv[1:] if not a.startswith("--")]
LOWER = "--lower" in sys.argv[1:]
BASELINE = "--write-baseline" in sys.argv[1:]
ROOT = args[0] if args else os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
DEBT_PATH = os.path.join(ROOT, "tools", "numeric", "numeric_mode_debt.json")
SCAN = ("engine", "libraries", "games", "apps", "editor", "plugins", "sdk", "tools", "platform", "demos", "examples")
CODE = (".h", ".hpp", ".cpp", ".mm", ".inc", ".inl")
OWNERS = re.compile(r"^engine/core/(Fixed[^/]*|Archive\.h|Hash\.h)$|^engine/(spatial|compute)/GpuFixedPoint\.h$")
SKIP_DIRS = {"third_party", "node_modules", ".git", "build", "dist"}
PATTERN = re.compile(r"\.raw\b|->raw\b|\bfromRaw\b|\bkFracBits\b|\bkOne\b")
COMMENT = re.compile(r"//[^\n]*|/\*.*?\*/", re.S)


def scan():
    counts = {}
    for top in SCAN:
        base = os.path.join(ROOT, top)
        if not os.path.isdir(base):
            continue
        for dirpath, dirnames, filenames in os.walk(base):
            dirnames[:] = sorted(d for d in dirnames if d not in SKIP_DIRS)
            for name in sorted(filenames):
                if not name.endswith(CODE):
                    continue
                path = os.path.join(dirpath, name)
                rel = os.path.relpath(path, ROOT).replace(os.sep, "/")
                if OWNERS.match(rel):
                    continue
                try:
                    text = open(path, encoding="utf-8", errors="replace").read()
                except OSError:
                    continue
                n = len(PATTERN.findall(COMMENT.sub("", text)))
                if n:
                    counts[rel] = n
    return counts


def main():
    counts = scan()
    if BASELINE:
        json.dump({"schema": 1, "files": dict(sorted(counts.items()))}, open(DEBT_PATH, "w", encoding="utf-8"), indent=1)
        print(f"numeric mode debt baseline: {len(counts)} files, {sum(counts.values())} uses")
        return 0
    debt = json.load(open(DEBT_PATH, encoding="utf-8"))["files"]
    errors = []
    for rel, n in sorted(counts.items()):
        limit = debt.get(rel)
        if limit is None:
            errors.append(f"{rel}: {n} new use(s) of Fixed::raw/fromRaw/kFracBits/kOne; use Real, bits(), fromRatio")
        elif n > limit:
            errors.append(f"{rel}: {n} uses of the fixed-point representation, limit {limit}; use Real, bits(), fromRatio")
    stale = {rel: lim for rel, lim in debt.items() if counts.get(rel, 0) < lim}
    if LOWER and stale:
        for rel in stale:
            if counts.get(rel, 0):
                debt[rel] = counts[rel]
            else:
                del debt[rel]
        json.dump({"schema": 1, "files": dict(sorted(debt.items()))}, open(DEBT_PATH, "w", encoding="utf-8"), indent=1)
        print(f"lowered {len(stale)} limit(s)")
        stale = {}
    for rel, lim in sorted(stale.items()):
        errors.append(f"{rel}: limit {lim} above the real count {counts.get(rel, 0)}; run check_numeric_mode.py --lower")
    total = sum(counts.values())
    if errors:
        print("\n".join(errors))
        print(f"numeric mode debt: FAIL ({len(errors)} problem(s); {len(counts)} files, {total} uses)")
        return 1
    print(f"numeric mode debt: ok ({len(counts)} files, {total} uses of the fixed-point representation left)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
