#!/usr/bin/env python3
"""ECS only — no objects, ever (CTest ecs_only_engine; owner rule in docs/agents/contracts/architecture-common.md).

Scans engine, library, game, plugin and runtime-app code for five kinds of object-model debt:

  undeclared_system  Simulation::addSystem / insertSystem calls without a SystemAccess declaration
                     (engine/sim/SystemAccess.h): a system must state what it reads and writes
  component_object   fields of `struct *Component` that hold behaviour: std::function, an owning or mutable
                     shared/unique pointer, or a value of a class type that has virtual or non-trivial methods
                     (shared_ptr<const Asset> references to immutable assets are allowed)
  entity_store       member vectors / maps documented as kept per entity ("sorted by entity", "ascending entity
                     index", "per entity index", ...): entity data hidden in a resource or a manager
  entity_map         std::map / std::unordered_map keyed by Entity anywhere, or keyed by uint64_t (packed entity
                     ids) in presentation code (engine/view, engine/fx, engine/audio, apps/client): per-entity state
                     in a manager instead of components
  virtual_sim        `virtual` in simulation code (game, sim, mechanics, actor, vehicles, buildings, physics,
                     world, physis, nav, animation, destruction, fluid, xr, gameplay, libraries): object
                     hierarchies and callback hosts instead of components, events and systems

Known debt is recorded per file and kind in tools/ecs/ecs_debt.json. A file or kind not listed, or a count above its
limit, fails. A limit above the real count also fails, so the debt only shrinks: after a migration run
`check_ecs.py --lower` to write the smaller limits (it never raises one). `--report` prints totals per kind and the
largest files. The audit behind these kinds and the migration plan E0-E9: docs/agents/ecs-only-audit.md.

Usage: check_ecs.py [REPO_ROOT] [--lower] [--report]"""
import json
import os
import re
import sys

args = [a for a in sys.argv[1:] if not a.startswith("--")]
LOWER = "--lower" in sys.argv[1:]
REPORT = "--report" in sys.argv[1:]
ROOT = args[0] if args else os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
DEBT_PATH = os.path.join(ROOT, "tools", "ecs", "ecs_debt.json")
SCAN = ("engine", "libraries", "games", "plugins", os.path.join("apps", "client"), os.path.join("apps", "server"),
        os.path.join("apps", "headless"))
SKIP_DIRS = ("third_party", "node_modules", os.path.join("engine", "experiments"))
CODE = (".h", ".hpp", ".cpp", ".mm", ".inc")
SIM_DIRS = tuple(d + "/" for d in (
    "engine/game", "engine/sim", "engine/mechanics", "engine/actor", "engine/vehicles", "engine/buildings",
    "engine/physics", "engine/world", "engine/physis", "engine/nav", "engine/animation", "engine/destruction",
    "engine/fluid", "engine/xr", "engine/gameplay", "libraries/include", "libraries/adapters", "games"))
PRESENTATION_DIRS = ("engine/view/", "engine/fx/", "engine/audio/", "apps/client/")
# The declaration type and the scheduler themselves.
EXEMPT = {"engine/sim/Simulation.h", "engine/sim/Simulation.cpp", "engine/sim/SystemAccess.h"}

SYSTEM_CALL = re.compile(r"\b(?:addSystem|insertSystem)\s*\(")
DECLARED_ARG = re.compile(r"\s*(?:\d+\s*,\s*)?(?:std::move\s*\(\s*)?(?:aiverse::)?(?:SystemAccess\b|\w*[Aa]ccess\w*\s*[,)(]|"
                          r"\w*[Dd]ecl\w*\s*[,)])")
COMPONENT = re.compile(r"\bstruct\s+(\w+Component\w*)\s*(?:final\s*)?\{")
CLASS_DEF = re.compile(r"^\s*class\s+(\w+)\s*(?:final\s*)?(?::[^{;]*)?\{", re.M)
BEHAVIOUR_FIELD = re.compile(r"std::function\s*<|(?:shared|unique)_ptr\s*<\s*(?!const\b)[\w:]+")
STORE_COMMENT = re.compile(r"(sorted by (?:entity|entityPacked)|ascending entity|by entity index|per entity index|"
                           r"keyed by entity|indexed by entity)", re.I)
MEMBER_CONTAINER = re.compile(r"std::(?:vector|map|unordered_map|set|unordered_set|deque)\s*<.*>\s*\w+\s*(?:=[^;]*|\{[^}]*\})?;")
ENTITY_MAP = re.compile(r"std::(?:unordered_)?map\s*<\s*(?:aiverse::)?Entity\b")
U64_MAP = re.compile(r"std::(?:unordered_)?map\s*<\s*(?:std::)?uint64_t\s*,")
VIRTUAL = re.compile(r"\bvirtual\b")


def strip(text):
    text = re.sub(r"/\*.*?\*/", lambda m: "\n" * m.group(0).count("\n"), text, flags=re.S)
    text = re.sub(r"//[^\n]*", "", text)
    return re.sub(r'"(?:\\.|[^"\\\n])*"', '""', text)


def files():
    for top in SCAN:
        for base, dirs, names in os.walk(os.path.join(ROOT, top)):
            rel_base = os.path.relpath(base, ROOT)
            dirs[:] = sorted(d for d in dirs if not any(os.path.join(rel_base, d).startswith(s) or d == s
                                                         for s in SKIP_DIRS))
            for name in sorted(names):
                if name.endswith(CODE):
                    path = os.path.join(base, name)
                    yield os.path.relpath(path, ROOT).replace(os.sep, "/"), path


def body_at(text, start):
    depth, i = 1, start
    while i < len(text) and depth:
        depth += (text[i] == "{") - (text[i] == "}")
        i += 1
    return text[start:i - 1]


def behaviour_classes(sources):
    """Classes (not structs) declared in engine and libraries: types with their own methods and invariants."""
    names = set()
    for rel, text in sources:
        if rel.startswith(("engine/", "libraries/")) and rel.endswith((".h", ".hpp")):
            names.update(CLASS_DEF.findall(strip(text)))
    return names - {"World", "Fixed", "Real", "Entity", "Json", "Archive", "Hasher", "Random"}


def scan():
    sources = []
    for rel, path in files():
        with open(path, encoding="utf-8", errors="replace") as f:
            sources.append((rel, f.read()))
    classes = behaviour_classes(sources)
    class_ref = re.compile(r"(?<![\w:])(?:\w+::)*(" + "|".join(sorted(map(re.escape, classes))) + r")\b(?!\s*[(:])") \
        if classes else None
    found = {}
    for rel, text in sources:
        code = strip(text)
        counts = {}
        if rel not in EXEMPT:
            n = 0
            for m in SYSTEM_CALL.finditer(code):
                if code[m.start() - 1:m.start()] in (":",) or re.match(r"\s*\)", code[m.end():]):
                    continue
                before = code[max(0, m.start() - 12):m.start()]
                if re.search(r"\b(?:void|auto|bool)\s+$", before):
                    continue   # a declaration or definition of a function with that name
                if not DECLARED_ARG.match(code[m.end():m.end() + 160]):
                    n += 1
            if n:
                counts["undeclared_system"] = n
        n = 0
        for m in COMPONENT.finditer(code):
            body = body_at(code, m.end())
            for line in body.split(";"):
                if "(" in line and ")" in line and "{" in line:
                    continue   # a helper method, not a field
                if BEHAVIOUR_FIELD.search(line) or (class_ref and class_ref.search(line)):
                    n += 1
        if n:
            counts["component_object"] = n
        n = sum(1 for line in text.split("\n") if STORE_COMMENT.search(line) and MEMBER_CONTAINER.search(line))
        if n:
            counts["entity_store"] = n
        n = len(ENTITY_MAP.findall(code))
        if rel.startswith(PRESENTATION_DIRS):
            n += len(U64_MAP.findall(code))
        if n:
            counts["entity_map"] = n
        if rel.startswith(SIM_DIRS):
            n = len(VIRTUAL.findall(code))
            if n:
                counts["virtual_sim"] = n
        if counts:
            found[rel] = counts
    return found


def report(found):
    totals, per = {}, {}
    for rel, counts in found.items():
        for kind, n in counts.items():
            totals[kind] = totals.get(kind, 0) + n
            per.setdefault(kind, []).append((n, rel))
    for kind in sorted(totals):
        print(f"{kind}: {totals[kind]} in {len(per[kind])} files")
        for n, rel in sorted(per[kind], reverse=True)[:8]:
            print(f"    {n:5}  {rel}")


def main():
    found = scan()
    if REPORT:
        report(found)
        return 0
    with open(DEBT_PATH, encoding="utf-8") as f:
        debt = json.load(f)
    errors, lowered = [], {}
    for rel in sorted(set(found) | set(debt)):
        have, limit = found.get(rel, {}), debt.get(rel, {})
        kept = {}
        for kind in sorted(set(have) | set(limit)):
            n, cap = have.get(kind, 0), limit.get(kind)
            if cap is None:
                errors.append(f"{rel}: {n} new {kind} hit(s); write it as components + declared systems "
                              f"(docs/agents/contracts/architecture-common.md, ECS only)")
            elif n > cap:
                errors.append(f"{rel}: {n} {kind} hit(s), debt limit {cap}")
            elif n < cap and not LOWER:
                errors.append(f"{rel}: {kind} debt shrank to {n} (limit {cap}): run tools/ecs/check_ecs.py --lower")
            if cap is not None and n:
                kept[kind] = min(n, cap)
        if kept:
            lowered[rel] = kept
    if LOWER:
        with open(DEBT_PATH, "w", encoding="utf-8") as f:
            json.dump(lowered, f, indent=1, sort_keys=True)
            f.write("\n")
        print(f"ecs debt: {sum(sum(c.values()) for c in lowered.values())} hit(s) in {len(lowered)} files")
        return 0
    if errors:
        print("\n".join(errors))
        print(f"FAIL ecs_only_engine: {len(errors)} problem(s)")
        return 1
    print(f"PASS ecs_only_engine: {sum(sum(c.values()) for c in found.values())} known debt hit(s) in "
          f"{len(found)} files, none new")
    return 0


if __name__ == "__main__":
    if "--init" in sys.argv[1:]:   # first baseline only: record the current state as debt
        with open(DEBT_PATH, "w", encoding="utf-8") as f:
            json.dump(scan(), f, indent=1, sort_keys=True)
            f.write("\n")
        sys.exit(0)
    sys.exit(main())
