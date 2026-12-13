#!/usr/bin/env python3
"""Gameplay-Lua policy audit (CPU only, read-only).

Owner rule: gameplay logic ships as C++ (project native/ modules); Lua is
allowed only for UI logic. The simulation loads rules/map "scripts" (Lua
simulation scripts) - always a violation. "viewScripts" are presentation Lua
(notifications, particles, sound), reported as warnings for review. Lua files
under ui/ are UI logic and allowed. Any other .lua file not referenced by UI is
reported as unclassified.

Lua twins (LivePatch Stage 39, docs/native-modules.md "Lua twins"): native/[<module>/]<id>.twin.lua is the
Debug-only Lua duplicate of a C++ module, checked against it by the parity test and sent as a lua:<id> preview on
devices that cannot load code. It is allowed (reported as a "twin" note) as long as no rules/map "scripts" list
loads it; C++ stays the source of truth.

Exempt projects (EXEMPT below) are reported as "exempt" notes and never fail: they are fixtures that test the
Lua API that remains for UI logic and LivePatch previews, not shipped gameplay.

Usage: lua_policy.py <project-dir> [--json]  (exit 1 on violations)
"""
import argparse
import json
import sys
from pathlib import Path, PurePosixPath


REPO_ROOT = Path(__file__).resolve().parents[2]
# Repository-relative project folders allowed to keep simulation Lua, with the reason (docs/lua-coverage.md).
EXEMPT = {
    "tests/checksums/games/lua_lab": "checksum fixture of the Lua API kept for UI logic and LivePatch previews "
                                     "(tests lua_lab_prototypes and tests/checksums); not shipped gameplay",
}


def exemption(project):
    try:
        rel = Path(project).resolve().relative_to(REPO_ROOT).as_posix()
    except ValueError:
        return None
    return EXEMPT.get(rel)


def safe_relative(path):
    p = PurePosixPath(path)
    return bool(path) and not p.is_absolute() and ".." not in p.parts and "\\" not in path


def is_ui_lua(path):
    p = PurePosixPath(path)
    return p.suffix == ".lua" and len(p.parts) > 1 and p.parts[0] == "ui"


def is_twin_lua(path):
    p = PurePosixPath(path)
    return p.name.endswith(".twin.lua") and len(p.parts) >= 2 and p.parts[0] == "native"


def _script_lists(doc):
    if not isinstance(doc, dict):
        return [], []
    sim = doc.get("scripts") if isinstance(doc.get("scripts"), list) else []
    view = doc.get("viewScripts") if isinstance(doc.get("viewScripts"), list) else []
    return [s for s in sim if isinstance(s, str)], [s for s in view if isinstance(s, str)]


def audit(project):
    root = Path(project)
    reason = exemption(root)
    if reason is not None:
        return [{"level": "exempt", "file": ".", "rule": "exempt-project", "detail": reason}]
    findings = []
    referenced = set()
    sources = [root / "rules.json"] + sorted((root / "maps").glob("*.json")) if (root / "maps").is_dir() \
        else [root / "rules.json"]
    for source in sources:
        if not source.is_file():
            continue
        try:
            doc = json.loads(source.read_text(encoding="utf-8"))
        except (OSError, ValueError):
            findings.append({"level": "error", "file": source.relative_to(root).as_posix(),
                             "rule": "unreadable-json", "detail": "cannot parse; scripts unknown"})
            continue
        sim, view = _script_lists(doc)
        rel = source.relative_to(root).as_posix()
        for script in sim:
            referenced.add(script)
            findings.append({"level": "error", "file": rel, "script": script, "rule": "gameplay-lua",
                             "detail": "simulation Lua; port to a C++ native module under native/"})
        for script in view:
            referenced.add(script)
            if not is_ui_lua(script):
                findings.append({"level": "warning", "file": rel, "script": script, "rule": "presentation-lua",
                                 "detail": "view Lua outside ui/; keep only if it is UI logic"})
    for path in sorted(root.rglob("*.lua")):
        rel = path.relative_to(root).as_posix()
        if rel.startswith(("build/", ".git/")) or rel in referenced or is_ui_lua(rel):
            continue
        if is_twin_lua(rel):
            findings.append({"level": "note", "file": rel, "rule": "lua-twin",
                             "detail": "Debug-only Lua twin of a C++ module (preview form, C++ is the source)"})
            continue
        findings.append({"level": "warning", "file": rel, "rule": "unclassified-lua",
                         "detail": "Lua file not referenced as UI logic"})
    return findings


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("project")
    ap.add_argument("--json", action="store_true")
    args = ap.parse_args(argv)
    findings = audit(args.project)
    if args.json:
        print(json.dumps(findings, indent=2))
    else:
        for f in findings:
            print("%s %s %s%s: %s" % (f["level"].upper(), f["rule"], f["file"],
                                      (" -> " + f["script"]) if "script" in f else "", f["detail"]))
        print("%d error(s), %d warning(s)" % (sum(f["level"] == "error" for f in findings),
                                            sum(f["level"] == "warning" for f in findings)))
    return 1 if any(f["level"] == "error" for f in findings) else 0


if __name__ == "__main__":
    sys.exit(main())
