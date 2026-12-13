#!/usr/bin/env python3
"""Fixed point is optional (owner rule 2026-12-12; CTest numeric_mode_debt).

Code written against the simulation scalar Real compiles in both numeric modes (deterministic: Real = Fixed,
float: Real = FloatReal). Two kinds of use are counted per file outside the owners of the representation
(engine/core/Fixed*.h/.cpp, FixedMath*, the Archive/Hasher codecs and the fixed-point shader helpers
engine/(spatial|compute)/GpuFixedPoint.h):

  representation  Fixed::raw, fromRaw, Fixed::kFracBits / kOne: exist only on Fixed, so the float build fails.
  bridge          q16(), fromQ16(), kQ16One, kQ16FracBits (engine/core/Fixed.h): explicit Q16 quantization that
                  compiles in both modes. Legitimate for integer algorithms (hash keys, centimetre grids, exact
                  predicates, integer GPU-twin buffers, network quantization); simulation maths should use Real.

Known counts are recorded per file in tools/numeric/numeric_mode_debt.json ("files" = representation, "bridge").
A file not listed, or a count above its limit, fails: write new code with Real, bits() for hashing and
Real::fromRatio / toDouble / realFromDouble at boundaries. A limit above the real count also fails, so the counts
only shrink: after a migration run `check_numeric_mode.py --lower`. A new integer algorithm that needs the bridge
records it with `--write-baseline` and says why in its handoff. A `.raw` of another type (byte buffers etc.) is
counted as representation too; prefer renaming such a field.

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
KINDS = {
    "files": re.compile(r"\.raw\b|->raw\b|\bfromRaw\b|\b(?:Fixed|Real)::(?:kFracBits|kOne)\b"),
    "bridge": re.compile(r"\bq16\s*\(|\bfromQ16\b|\bkQ16One\b|\bkQ16FracBits\b"),
}
LABEL = {"files": "uses of the fixed-point representation (Fixed::raw/fromRaw/kFracBits/kOne)",
         "bridge": "Q16 bridge uses (q16/fromQ16/kQ16One)"}
COMMENT = re.compile(r"//[^\n]*|/\*.*?\*/", re.S)


def scan():
    counts = {k: {} for k in KINDS}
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
                if OWNERS.match(rel) or rel.startswith("tools/numeric/"):
                    continue
                try:
                    text = COMMENT.sub("", open(path, encoding="utf-8", errors="replace").read())
                except OSError:
                    continue
                for kind, pattern in KINDS.items():
                    n = len(pattern.findall(text))
                    if n:
                        counts[kind][rel] = n
    return counts


def save(debt):
    out = {"schema": 2}
    for kind in KINDS:
        out[kind] = dict(sorted(debt.get(kind, {}).items()))
    json.dump(out, open(DEBT_PATH, "w", encoding="utf-8"), indent=1)


def main():
    counts = scan()
    if BASELINE:
        save(counts)
        print("numeric mode debt baseline: " + "; ".join(
            f"{kind} {len(c)} files, {sum(c.values())} uses" for kind, c in counts.items()))
        return 0
    debt = json.load(open(DEBT_PATH, encoding="utf-8"))
    errors, lowered = [], 0
    for kind in KINDS:
        limits = debt.setdefault(kind, {})
        for rel, n in sorted(counts[kind].items()):
            limit = limits.get(rel)
            if limit is None:
                errors.append(f"{rel}: {n} new {LABEL[kind]}; use Real, bits(), fromRatio, realFromDouble")
            elif n > limit:
                errors.append(f"{rel}: {n} {LABEL[kind]}, limit {limit}; use Real, bits(), fromRatio, realFromDouble")
        stale = {rel: lim for rel, lim in limits.items() if counts[kind].get(rel, 0) < lim}
        if LOWER:
            for rel in stale:
                if counts[kind].get(rel, 0):
                    limits[rel] = counts[kind][rel]
                else:
                    del limits[rel]
            lowered += len(stale)
            continue
        for rel, lim in sorted(stale.items()):
            errors.append(f"{rel}: {kind} limit {lim} above the real count {counts[kind].get(rel, 0)}; "
                          "run check_numeric_mode.py --lower")
    if LOWER:
        save(debt)
        print(f"lowered {lowered} limit(s)")
    summary = "; ".join(f"{len(c)} files / {sum(c.values())} {LABEL[k]}" for k, c in counts.items())
    if errors:
        print("\n".join(errors))
        print(f"numeric mode debt: FAIL ({len(errors)} problem(s); {summary})")
        return 1
    print(f"numeric mode debt: ok ({summary})")
    return 0


if __name__ == "__main__":
    sys.exit(main())
