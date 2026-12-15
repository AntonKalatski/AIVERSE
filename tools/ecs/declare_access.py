#!/usr/bin/env python3
"""Turn measured ECS access into SystemAccess declarations.

Run any simulation with AIVERSE_ECS_ACCESS_DISCOVERY=<file> (tests, headless matches, CTest): every Simulation
appends one JSON line per system with the component / resource types it really read and wrote
(Simulation::setAccessDiscovery). This tool merges those lines by system name and prints, for each system, the
SystemAccess builder that covers everything it was seen to touch:

    AIVERSE_ECS_ACCESS_DISCOVERY=$TMPDIR/access.jsonl ./aiverse_tests
    python3 tools/ecs/declare_access.py $TMPDIR/access.jsonl --undeclared --strip aiverse::game:: --strip aiverse::

A measured declaration covers only the paths the runs took: read the system before pasting it, add what rare
branches touch, and keep the access audit (Simulation::setAccessAudit) on in tests so a missed write is reported.
Mutable World calls count as writes even when they only read (resource<T>(), get<T>(), each<T>()): switch such reads
to resourceConst / tryGetConst / eachExistingConst to declare them as reads.
"""
import argparse
import json
import sys


def load(paths):
    systems = {}
    for path in paths:
        with open(path, encoding="utf-8") as f:
            for line in f:
                line = line.strip()
                if not line:
                    continue
                row = json.loads(line)
                d = systems.setdefault(row["system"], {"declared": False, "runs": 0, "structural": False,
                                                       "reads": set(), "writes": set(),
                                                       "resourceReads": set(), "resourceWrites": set()})
                d["declared"] = d["declared"] or row.get("declared", False)
                d["runs"] += row.get("runs", 0)
                d["structural"] = d["structural"] or row.get("structural", False)
                for k in ("reads", "writes", "resourceReads", "resourceWrites"):
                    d[k].update(row.get(k, []))
    return systems


def short(name, strips):
    for s in strips:
        name = name.replace(s, "")
    return name


def builder(name, d, strips, stage=None):
    reads = sorted(short(t, strips) for t in d["reads"] - d["writes"])
    writes = sorted(short(t, strips) for t in d["writes"])
    rreads = sorted(short(t, strips) for t in d["resourceReads"] - d["resourceWrites"])
    rwrites = sorted(short(t, strips) for t in d["resourceWrites"])
    parts = [f'SystemAccess::named("{name}")']
    for method, types in (("read", reads), ("write", writes), ("readResource", rreads), ("writeResource", rwrites)):
        if types:
            parts.append(f".{method}<{', '.join(types)}>()")
    if d["structural"]:
        parts.append(".changesStructure()")
    if stage:
        parts.append(f'.stage("{stage}")')
    return "".join(parts)


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("files", nargs="+", help="AIVERSE_ECS_ACCESS_DISCOVERY output files")
    ap.add_argument("--undeclared", action="store_true", help="only systems registered without a SystemAccess")
    ap.add_argument("--system", action="append", default=[], help="only these system names (repeatable)")
    ap.add_argument("--strip", action="append", default=[], help="namespace prefix to drop from type names")
    ap.add_argument("--json", action="store_true", help="print the merged access as JSON")
    a = ap.parse_args()
    systems = load(a.files)
    picked = {n: d for n, d in sorted(systems.items())
              if (not a.undeclared or not d["declared"]) and (not a.system or n in a.system)}
    if a.json:
        json.dump({n: {k: (sorted(v) if isinstance(v, set) else v) for k, v in d.items()} for n, d in picked.items()},
                  sys.stdout, indent=1)
        print()
        return 0
    for n, d in picked.items():
        print(f"// {n}: {d['runs']} runs")
        print(builder(n, d, a.strip))
    return 0


if __name__ == "__main__":
    sys.exit(main())
