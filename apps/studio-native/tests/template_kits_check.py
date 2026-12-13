#!/usr/bin/env python3
"""Studio template kits (apps/studio-native/template-kits.json): the only place where a genre is named.

A kit maps a template genre chosen at project creation to existing capability packages and acceptance scenarios.
Checks: unique ids, every package exists in libraries/catalog.json, non-empty acceptance and integration lists,
aliases point at kits. Usage: template_kits_check.py [REPO_ROOT]"""
import json
import pathlib
import sys

root = pathlib.Path(sys.argv[1] if len(sys.argv) > 1 else pathlib.Path(__file__).resolve().parents[3])
kits = json.loads((root / "apps/studio-native/template-kits.json").read_text(encoding="utf-8"))
packages = {row["id"] for row in json.loads((root / "libraries/catalog.json").read_text(encoding="utf-8"))["packages"]}
errors = []
ids = [k["id"] for k in kits["kits"]]
if len(ids) != len(set(ids)):
    errors.append("duplicate kit ids")
for kit in kits["kits"]:
    missing = sorted(set(kit["packages"]) - packages)
    if missing:
        errors.append(f"{kit['id']}: unknown packages {missing}")
    for key in ("family", "packages", "acceptance", "integration"):
        if not kit.get(key):
            errors.append(f"{kit['id']}: empty {key}")
for alias, target in kits.get("aliases", {}).items():
    if target not in ids:
        errors.append(f"alias {alias} -> unknown kit {target}")
for e in errors:
    print("FAIL:", e)
print(f"template kits: {len(ids)} kits, {len(errors)} error(s)")
sys.exit(1 if errors else 0)
