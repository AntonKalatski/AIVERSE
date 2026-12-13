#!/usr/bin/env python3
"""Compute twin catalog guard (CTest compute_twin_catalog).

engine/compute/ComputeTwinCatalog.h lists every compute algorithm with a GPU twin and every explicit exemption. The
compute profiler, the CPU/GPU execution policy, Studio and MCP read that table, so a twin that is not in it is
invisible to them. This check fails when:

- a catalog row names a header that does not exist, an id is duplicated or does not start with `<area>.`;
- a `Gpu*.h` header under engine/ or libraries/ is neither a catalog twin / reference nor listed with a reason in
  tools/compute/gpu_support_headers.json (shader helpers, buffer layouts, render pipeline, resource lifetime);
- a support entry is stale (file gone, or the header became a catalog twin);
- a file carries a `GPU-TWIN: exempt` marker but the catalog does not name it.

Usage: check_twin_catalog.py [REPO_ROOT] [--json]   (--json prints the parsed catalog for tools and docs)"""
import json
import os
import re
import sys

args = [a for a in sys.argv[1:] if not a.startswith("--")]
ROOT = args[0] if args else os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
CATALOG = "engine/compute/ComputeTwinCatalog.h"
SUPPORT = "tools/compute/gpu_support_headers.json"
ROW = re.compile(r'^\s*X\("([^"]*)",\s*"([^"]*)",\s*"([^"]*)",\s*"([^"]*)",\s*(\w+)\)\s*\\?\s*$')
ID = re.compile(r"^[a-z0-9]+\.[a-z0-9_]+$")
CHECKS = {"BitExact", "Tolerance", "Conservative", "Exempt"}
SCAN = ("engine", "libraries")
CODE = (".h", ".hpp", ".cpp", ".mm")


def rel(path):
    return os.path.relpath(path, ROOT).replace(os.sep, "/")


def parse_catalog():
    rows, inside = [], False
    with open(os.path.join(ROOT, CATALOG), encoding="utf-8") as f:
        for line in f:
            if line.startswith("#define AIVERSE_COMPUTE_TWINS(X)"):
                inside = True
                continue
            if inside:
                m = ROW.match(line)
                if not m:
                    break
                rows.append(dict(zip(("id", "area", "cpu", "gpu", "check"), m.groups())))
                if not line.rstrip().endswith("\\"):
                    break
    return rows


def walk():
    for top in SCAN:
        for dirpath, dirnames, filenames in os.walk(os.path.join(ROOT, top)):
            dirnames[:] = sorted(d for d in dirnames if d not in {"third_party", "node_modules", ".git"})
            for name in sorted(filenames):
                if name.endswith(CODE):
                    yield os.path.join(dirpath, name)


def main():
    rows = parse_catalog()
    if "--json" in sys.argv[1:]:
        print(json.dumps(rows, indent=2))
        return 0
    errors = []
    if len(rows) < 10:
        errors.append(f"{CATALOG}: parsed only {len(rows)} rows; keep one X(...) row per line")
    seen = set()
    for r in rows:
        if r["id"] in seen:
            errors.append(f"duplicate id {r['id']}")
        seen.add(r["id"])
        if not ID.match(r["id"]) or not r["id"].startswith(r["area"] + "."):
            errors.append(f"{r['id']}: id must be `<area>.<snake_name>` with area {r['area']}")
        if r["check"] not in CHECKS:
            errors.append(f"{r['id']}: unknown check {r['check']}")
        if (r["check"] == "Exempt") != (r["gpu"] == ""):
            errors.append(f"{r['id']}: exempt rows have no GPU header, other rows need one")
        for key in ("cpu", "gpu"):
            if r[key] and not os.path.isfile(os.path.join(ROOT, r[key])):
                errors.append(f"{r['id']}: {key} header {r[key]} does not exist")
    named = {r["cpu"] for r in rows} | {r["gpu"] for r in rows if r["gpu"]}
    twins = {r["gpu"] for r in rows if r["gpu"]}

    support = json.load(open(os.path.join(ROOT, SUPPORT), encoding="utf-8"))["headers"]
    for path, reason in support.items():
        if not reason.strip():
            errors.append(f"{SUPPORT}: {path} needs a reason")
        if not os.path.isfile(os.path.join(ROOT, path)):
            errors.append(f"{SUPPORT}: {path} no longer exists; remove it")
        if path in twins:
            errors.append(f"{SUPPORT}: {path} is a catalog twin; remove it from the support list")

    for path in walk():
        r = rel(path)
        name = os.path.basename(r)
        if name.startswith("Gpu") and name.endswith(".h") and r not in named and r not in support:
            errors.append(f"{r}: GPU header is not in {CATALOG} and not in {SUPPORT}. A compute twin gets a catalog "
                          f"row (id, CPU reference, check); other GPU code gets a support entry with its reason")
        try:
            text = open(path, encoding="utf-8", errors="replace").read()
        except OSError:
            continue
        if "GPU-TWIN: exempt" in text and r not in named and r != CATALOG:
            errors.append(f"{r}: has a `GPU-TWIN: exempt` marker but {CATALOG} does not name this file")

    for e in errors:
        print("compute_twin_catalog:", e)
    if errors:
        return 1
    bit = sum(r["check"] == "BitExact" for r in rows)
    ex = sum(r["check"] == "Exempt" for r in rows)
    print(f"compute_twin_catalog: OK, {len(rows)} algorithms ({bit} bit-exact, {len(rows) - bit - ex} tolerance/"
          f"conservative, {ex} exempt), {len(support)} support headers")
    return 0


if __name__ == "__main__":
    sys.exit(main())
