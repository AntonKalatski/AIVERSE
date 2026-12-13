#!/usr/bin/env python3
"""Layer check: a source file may include only its own layer or a lower one.

    engine/  <  libraries/  <  modules/<name>/  <  apps/, tools/, tests/, games/

- engine/ and libraries/ never include modules/ or apps/ (no genre host under shared code);
- one module never includes another module (modules/strategic -> modules/rts is debt);
- modules/ never include apps/.

Known debt is listed in tools/layers/allowlist.json as "<file> -> <included file>" with the
debt id from docs/no-genre-split-audit.md (G1-G9) or docs/architecture-layers.md (L1-...).
New edges fail. Allowlisted edges that no longer exist also fail, so the list only shrinks.

Subsystems with inner layers (tools/layers/subsystems.json, e.g. VIVID core < asset < runtime < authoring) are checked
too, without an allowlist: every source file of the subsystem belongs to exactly one layer, a layer includes only its own
or a lower layer, an "engine_free" layer includes no repository file outside the subsystem, and inside the facade
"scopes" (minus "exempt" test folders) only the listed facade files may include headers of the facade layer or above.

Inside engine/ the top-level folders are ordered in tiers (tools/layers/engine_tiers.json, foundation < formats < device <
simulation-core < simulation < presentation < host): a folder includes only its own tier or a lower one. Every engine
folder must be assigned to a tier. Existing inversions are listed under "debt" in the same file (ratchet: a new inversion
fails, a fixed one must be removed with --update).

The build is checked too: an engine target (a library whose sources are all under engine/) never links a library
package (AIVERSE::lib_*, AIVERSE::libraries, ...) and never adds libraries/include to its include path; no allowlist.

Usage: tools/layers/check_layers.py [--update]   (--update rewrites the allowlist with the current edges, keeping ids)"""
import json, re, sys
from pathlib import Path

root = ROOT = Path(__file__).resolve().parents[2]
allow_path = root / "tools/layers/allowlist.json"
INC = re.compile(r'^\s*#\s*include\s*["<]([^">]+)[">]', re.M)
EXT = {".h", ".hpp", ".cpp", ".cc", ".mm", ".m", ".inc"}
SEARCH = [root, root / "libraries/include", root / "engine", root / "modules"]


def layer(rel):
    p = rel.parts
    if p[0] == "engine":
        return (0, "engine")
    if p[0] == "libraries":
        return (1, "libraries")
    if p[0] == "modules" and len(p) > 1:
        return (2, "modules/" + p[1])
    if p[0] in ("apps", "tools", "tests", "examples", "platform", "plugins", "games"):
        return (3, p[0])
    return None


def resolve(src, inc, top=None):
    top = top or root
    search = SEARCH if top == root else [top, top / "libraries/include", top / "engine", top / "modules"]
    for base in [src.parent] + search:
        cand = (base / inc).resolve()
        if cand.is_file():
            try:
                return cand.relative_to(top.resolve())
            except ValueError:
                return None
    return None


def edges():
    out = set()
    for top in ("engine", "libraries", "modules"):
        for f in (root / top).rglob("*"):
            if f.suffix not in EXT or not f.is_file() or "third_party" in f.parts or "node_modules" in f.parts:
                continue
            rel = f.relative_to(root)
            a = layer(rel)
            for inc in INC.findall(f.read_text(encoding="utf-8", errors="replace")):
                t = resolve(f, inc)
                if t is None:
                    continue
                b = layer(t)
                if a is None or b is None:
                    continue
                bad = b[0] > a[0] or (a[0] == b[0] == 2 and a[1] != b[1])
                if bad:
                    out.add(f"{rel.as_posix()} -> {t.as_posix()}")
    return out


TIERS_PATH = root / "tools/layers/engine_tiers.json"


def engine_tier_edges(top=None):
    """(inverted file edges, problems): includes from an engine folder to a folder of a higher tier."""
    top = top or ROOT
    path = top / "tools/layers/engine_tiers.json"
    if not path.exists():
        return set(), []
    spec = json.loads(path.read_text(encoding="utf-8"))
    rank, problems = {}, []
    for i, tier in enumerate(spec["tiers"]):
        for d in tier["dirs"]:
            if d in rank:
                problems.append(f"engine/{d}: listed in two tiers")
            rank[d] = i
    names = [t["name"] for t in spec["tiers"]]
    for d in sorted(x.name for x in (top / "engine").iterdir() if x.is_dir()):
        if d not in rank and any(f.suffix in EXT for f in (top / "engine" / d).rglob("*") if f.is_file()):
            problems.append(f"engine/{d}: not assigned to a tier in tools/layers/engine_tiers.json")
    for d in sorted(rank):
        if not (top / "engine" / d).is_dir():
            problems.append(f"engine/{d}: listed in tools/layers/engine_tiers.json but missing")
    out = set()
    for f in (top / "engine").rglob("*"):
        if f.suffix not in EXT or not f.is_file() or "third_party" in f.parts:
            continue
        rel = f.relative_to(top)
        if len(rel.parts) < 3 or rel.parts[1] not in rank:
            continue
        a = rank[rel.parts[1]]
        for inc in INC.findall(f.read_text(encoding="utf-8", errors="replace")):
            t = resolve(f, inc, top)
            if t is None or t.parts[0] != "engine" or len(t.parts) < 3 or t.parts[1] not in rank:
                continue
            if rank[t.parts[1]] > a:
                out.add(f"{rel.as_posix()} ({names[a]}) -> {t.as_posix()} ({names[rank[t.parts[1]]]})")
    return out, problems


def debt_id(edge):
    src, dst = edge.split(" -> ")
    if "Kingston" in dst or "/kingston/" in dst or "RtsBwAI" in dst:
        return "G3"
    if dst.startswith("engine/actor/"):
        return "G4"
    if dst.startswith("modules/rts/"):
        return "G3"
    if src.startswith("engine/") and dst.startswith("libraries/"):
        return "L1"
    return "L0"


LIB_TARGET = re.compile(r"AIVERSE::(lib_\w+|libraries|gameplay_native|mechanics|genre|strategy|navmesh|session|aiverse_bots|fps_bots|"
                        r"animation_ecs|MotionWeave|motionweave|InputFlow)\b|\baiverse_(lib_\w+|libraries|gameplay_native|mechanics_library|"
                        r"strategy_library|navmesh_library|session_library|animation_ecs|motionweave)\b")


def cmake_violations():
    """Engine targets that link a library package or include libraries/include (CMakeLists.txt, engine/**/CMakeLists.txt)."""
    files = [root / "CMakeLists.txt"] + sorted((root / "engine").rglob("CMakeLists.txt"))
    sources, calls = {}, []
    for f in files:
        text = f.read_text(encoding="utf-8", errors="ignore")
        base = f.parent.relative_to(root)
        for m in re.finditer(r"\b(add_library|target_sources)\((\w+)([^)]*)\)", text):
            for src in re.findall(r"[\w./${}-]+\.(?:cpp|cc|mm|c)\b", m.group(3)):
                src = src.replace("${PROJECT_SOURCE_DIR}/", "").replace("${CMAKE_CURRENT_SOURCE_DIR}/", "")
                path = (base / src) if not str(base) == "." else Path(src)
                sources.setdefault(m.group(2), []).append(Path(*[x for x in path.parts]).as_posix())
        for m in re.finditer(r"\btarget_(link_libraries|include_directories)\((\w+)([^)]*)\)", text, re.S):
            calls.append((f.relative_to(root).as_posix(), m.group(1), m.group(2), m.group(3)))
    def norm(p):
        parts = []
        for x in Path(p).parts:
            if x == "..":
                parts and parts.pop()
            else:
                parts.append(x)
        return "/".join(parts)
    engine_targets = {t for t, s in sources.items() if s and all(norm(x).startswith("engine/") for x in s)}
    engine_targets |= {"aiverse_engine", "aiverse_game", "aiverse_world", "aiverse_actor", "aiverse_vehicles", "aiverse_view",
                       "aiverse_motionweave_core", "aiverse_net", "aiverse_authority"}   # also INTERFACE and generated-source targets
    out = []
    for f, kind, target, body in calls:
        if target not in engine_targets:
            continue
        if kind == "link_libraries" and LIB_TARGET.search(body):
            out.append(f"{f}: {target} links {LIB_TARGET.search(body).group(0)}")
        if kind == "include_directories" and "libraries/include" in body:
            out.append(f"{f}: {target} includes libraries/include")
    return out


def subsystem_violations(top=None):
    """Inner layers of subsystems (tools/layers/subsystems.json). No allowlist: a violation is fixed, not recorded."""
    root = top or ROOT
    path = root / "tools/layers/subsystems.json"
    if not path.exists():
        return []
    out = []
    for sub, spec in json.loads(path.read_text(encoding="utf-8")).items():
        base = root / sub
        order = spec["order"]
        owner = {}
        for name, files in spec["layers"].items():
            if name not in order:
                out.append(f"{sub}: unknown layer {name}")
                continue
            for f in files:
                if f in owner:
                    out.append(f"{sub}/{f}: listed in layers {owner[f]} and {name}")
                owner[f] = name
                if not (base / f).is_file():
                    out.append(f"{sub}/{f}: listed in layer {name} but missing")
        present = {f.relative_to(base).as_posix() for f in base.rglob("*") if f.is_file() and f.suffix in EXT}
        for f in sorted(present - owner.keys()):
            out.append(f"{sub}/{f}: not assigned to a layer in tools/layers/subsystems.json")
        rank = {f: order.index(layer) for f, layer in owner.items()}
        free = set(spec.get("engine_free", []))
        for f in sorted(present & owner.keys()):
            src = base / f
            for inc in INC.findall(src.read_text(encoding="utf-8", errors="replace")):
                t = resolve(src, inc, root)
                if t is None:
                    continue
                inside = t.as_posix().startswith(sub + "/")
                if inside:
                    dst = t.relative_to(Path(sub)).as_posix()
                    if dst in rank and rank[dst] > rank[f]:
                        out.append(f"{sub}/{f} ({owner[f]}) -> {sub}/{dst} ({owner[dst]}): a lower layer includes a higher one")
                elif owner[f] in free:
                    out.append(f"{sub}/{f} ({owner[f]}) -> {t.as_posix()}: layer {owner[f]} must not include anything outside {sub}")
        facade = spec.get("facade")
        if not facade:
            continue
        allowed = set(facade["files"])
        for f in sorted(allowed):
            if not (root / f).is_file():
                out.append(f"{f}: facade file listed in tools/layers/subsystems.json but missing")
        level = order.index(facade["layer"])
        for scope in facade["scopes"]:
            for src in sorted((root / scope).rglob("*")):
                if not src.is_file() or src.suffix not in EXT:
                    continue
                rel = src.relative_to(root).as_posix()
                if rel in allowed or any(rel.startswith(x) for x in facade.get("exempt", [])):
                    continue
                for inc in INC.findall(src.read_text(encoding="utf-8", errors="replace")):
                    t = resolve(src, inc, root)
                    if t is None or not t.as_posix().startswith(sub + "/"):
                        continue
                    dst = t.relative_to(Path(sub)).as_posix()
                    if dst in rank and rank[dst] >= level:
                        out.append(f"{rel} -> {t.as_posix()} ({owner[dst]}): only the facade files may include the {facade['layer']} layer here")
    return out


def main():
    current = edges()
    allow = json.loads(allow_path.read_text(encoding="utf-8")) if allow_path.exists() else {}
    tier_edges, tier_problems = engine_tier_edges()
    if "--update" in sys.argv:
        data = {e: allow.get(e, debt_id(e)) for e in sorted(current)}
        allow_path.write_text(json.dumps(data, indent=1, ensure_ascii=False) + "\n", encoding="utf-8")
        print(f"layers allowlist: {len(data)} edges written")
        spec = json.loads(TIERS_PATH.read_text(encoding="utf-8"))
        old = spec.get("debt", {})
        spec["debt"] = {e: old.get(e, "T0") for e in sorted(tier_edges)}
        TIERS_PATH.write_text(json.dumps(spec, indent=1, ensure_ascii=False) + "\n", encoding="utf-8")
        print(f"engine tier debt: {len(spec['debt'])} edges written")
        sys.exit(0)

    new = sorted(current - allow.keys())
    gone = sorted(allow.keys() - current)
    for e in new:
        print("NEW layer violation:", e)
    for e in gone:
        print("FIXED, remove from allowlist:", e)
    summary = {}
    for e in current:
        summary[allow.get(e, "new")] = summary.get(allow.get(e, "new"), 0) + 1
    print("layer edges by debt id:", dict(sorted(summary.items())))
    build = cmake_violations()
    for v in build:
        print("ENGINE TARGET DEPENDS ON LIBRARIES:", v)
    if build:
        print("Engine targets never link library packages (docs/architecture-layers.md): move the code into engine/.")
        sys.exit(1)
    inner = subsystem_violations()
    for v in inner:
        print("SUBSYSTEM LAYER VIOLATION:", v)
    if inner:
        print("Subsystem layers and facades: tools/layers/subsystems.json (VIVID: docs/vivid.md).")
        sys.exit(1)
    for v in tier_problems:
        print("ENGINE TIER PROBLEM:", v)
    tier_debt = json.loads(TIERS_PATH.read_text(encoding="utf-8")).get("debt", {}) if TIERS_PATH.exists() else {}
    tier_new = sorted(tier_edges - tier_debt.keys())
    tier_gone = sorted(tier_debt.keys() - tier_edges)
    for e in tier_new:
        print("NEW engine tier inversion:", e)
    for e in tier_gone:
        print("FIXED engine tier inversion, remove from debt:", e)
    print(f"engine tier inversions: {len(tier_edges)} (debt {len(tier_debt)})")
    if tier_problems or tier_new or tier_gone:
        print("Engine tiers: tools/layers/engine_tiers.json (docs/architecture-layers.md#tiers-inside-the-engine).")
        sys.exit(1)
    if new or gone:
        print("See docs/architecture-layers.md. Fix the include, or (debt only) run tools/layers/check_layers.py --update.")
        sys.exit(1)
    print("layers: OK")


if __name__ == "__main__":
    main()
