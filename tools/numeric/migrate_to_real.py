#!/usr/bin/env python3
"""Mechanical step of the numeric-mode migration: the simulation scalar type Fixed -> Real.

In the deterministic build Real is Fixed, so this rename changes no generated code; it makes the code compile in the
float build where Real is FloatReal. Only the type name changes, never identifiers that merely contain it
(FixedMatrix, isFixed), never text inside comments or string literals, never enumerators (`Mode::Fixed`, lines
declaring an enum) and never a qualified name other than `aiverse::Fixed`. Uses of the Q47.16 representation
(.raw, fromRaw, kFracBits, kOne) are left for review: tools/numeric/check_numeric_mode.py counts them.

Keep Fixed by name where a value must stay deterministic in every mode (network input quantization, data hashes):
list such files with --keep.

Usage: migrate_to_real.py [--keep PATH]... [--dry-run] FILE_OR_DIR..."""
import os
import re
import sys

CODE = (".h", ".hpp", ".cpp", ".mm", ".inc", ".inl")
NEVER = re.compile(r"(^|/)engine/core/(Fixed[^/]*|Archive\.h|Hash\.h|NumericMode\.h)$|(^|/)engine/(spatial|compute)/GpuFixedPoint\.h$|(^|/)engine/compute/GpuReal\.h$|(^|/)third_party/")
TOKEN = re.compile(r'//[^\n]*|/\*.*?\*/|R"([^(\s]*)\(.*?\)\1"|"(?:\\.|[^"\\\n])*"|\'(?:\\.|[^\'\\\n])*\'|\bFixed\b', re.S)


def rewrite(text):
    out, pos, n = [], 0, 0
    for m in TOKEN.finditer(text):
        if m.group(0) != "Fixed":
            continue
        start = m.start()
        line_start = text.rfind("\n", 0, start) + 1
        line_end = text.find("\n", start)
        line = text[line_start:line_end if line_end >= 0 else len(text)]
        before = text[max(0, start - 64):start]
        if re.search(r"\benum\b", line):
            continue
        if before.endswith("::") and not before.endswith("aiverse::"):
            continue
        after = text[m.end():m.end() + 2]
        if re.match(r"\s*=", text[m.end():m.end() + 3]) and re.search(r"[{,]\s*$", before):
            continue  # enumerator in a multi-line enum body: `Fixed = 7,`
        out.append(text[pos:start]); out.append("Real"); pos = m.end(); n += 1
    out.append(text[pos:])
    return "".join(out), n


def main():
    args, keep, dry = [], set(), False
    it = iter(sys.argv[1:])
    for a in it:
        if a == "--keep": keep.add(os.path.normpath(next(it)))
        elif a == "--dry-run": dry = True
        else: args.append(a)
    files = []
    for a in args:
        if os.path.isdir(a):
            for d, dirs, names in os.walk(a):
                dirs[:] = sorted(x for x in dirs if x not in {"third_party", "build", "node_modules", ".git"})
                files += [os.path.join(d, x) for x in sorted(names) if x.endswith(CODE)]
        else:
            files.append(a)
    total = changed = 0
    for f in files:
        rel = os.path.normpath(f).replace(os.sep, "/")
        if NEVER.search(rel) or os.path.normpath(f) in keep:
            continue
        text = open(f, encoding="utf-8").read()
        new, n = rewrite(text)
        if n:
            changed += 1; total += n
            if not dry:
                open(f, "w", encoding="utf-8").write(new)
    print(f"{'would rename' if dry else 'renamed'} {total} Fixed -> Real in {changed} files")
    return 0


if __name__ == "__main__":
    sys.exit(main())
