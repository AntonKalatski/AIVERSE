"""SHATTER D2/D8: destruction_bake, destruction_inspect and destruction_preview through the native Modeling workspace (the same op MCP and Studio call).

Creates a wall model, bakes it into a destruction asset, checks the saved revision, the written
models/<name>.destruction.json, determinism for a seed and the revision guard.
"""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
CLI = Path(sys.argv[1]).resolve()


def run(project, operation, arguments):
    request = json.dumps({"op": operation, "arguments": arguments}) + "\n"
    result = subprocess.run([CLI, project, ROOT], input=request, text=True, capture_output=True, timeout=60,
                            env=dict(os.environ, AIVERSE_TEMPLATES_DIR=str(project.parent)))
    if result.returncode:
        raise RuntimeError(result.stderr or result.stdout)
    return json.loads(result.stdout.splitlines()[-1])


def checked(project, op, args):
    result = run(project, op, args)
    if result.get("error") or result.get("ok") is False:
        raise RuntimeError(result)
    return result


WALL = {"version": 1, "parameters": {}, "materials": [{"id": "default"}, {"id": "stone"}], "clips": [], "skins": [],
        "graph": None, "nodes": [{"id": "wall", "material": "stone", "translation": [0, 0.5, 0],
                   "geometry": {"kind": "box", "size": [1, 1, 0.3]}}]}


def bake(project, name, revision, seed):
    return checked(project, "destruction_bake", {"name": name, "node": "wall", "pieces": 8, "seed": seed,
                                                 "expectedRevision": revision,
                                                 "options": {"interiorMaterial": "stone-inner"}})


def main():
    with tempfile.TemporaryDirectory(prefix="aiverse-destruction-") as temp:
        project = Path(temp) / "game"
        project.mkdir()
        (project / "game.json").write_text('{"name":"Destruction","id":"destruction","maps":[]}')
        (project / "rules.json").write_text('{"types":{"object":{}}}')
        for name in ("a", "b"):
            assert checked(project, "modeling_create", {"name": name, "document": WALL})["revision"] == 1
        out = bake(project, "a", 1, 7)
        assert out["revision"] == 2 and out["path"].endswith("models/a.destruction.json"), out
        asset = json.loads((project / out["path"]).read_text())
        assert asset["format"] == "aiverse.destruction" and asset["version"] == 1 and asset["id"] == "a"
        assert asset["model"] == "models/a.glb" and asset["interiorMaterial"] == "stone-inner"
        assert len(asset["chunks"]) == out["chunks"] and len(asset["bonds"]) == out["bonds"] >= 1
        assert asset["chunks"][0]["parent"] == -1 and all(c["parent"] == 0 for c in asset["chunks"][1:])
        # Same seed, same asset (apart from the id).
        other = json.loads((project / bake(project, "b", 1, 7)["path"]).read_text())
        assert other["chunks"] == asset["chunks"] and other["bonds"] == asset["bonds"]
        # Stale revision is refused and writes nothing new.
        stale = run(project, "destruction_bake", {"name": "a", "node": "wall", "pieces": 8, "expectedRevision": 1})
        assert stale.get("error") or stale.get("ok") is False, stale
        # Unknown node is refused.
        bad = run(project, "destruction_bake", {"name": "a", "node": "nope", "pieces": 4, "expectedRevision": 2})
        assert bad.get("error") or bad.get("ok") is False, bad

        # D8: inspect and headless preview of the baked asset.
        info = checked(project, "destruction_inspect", {"name": "a"})
        assert info["chunks"] == len(asset["chunks"]) and info["levels"] == 2 and info["anchoredChunks"] >= 1, info
        assert info["runtimeFracture"] is False and isinstance(info["warnings"], list)
        root_id = asset["chunks"][0]["id"]
        shot = {"name": "a", "shots": [{"chunk": root_id, "amount": 1000000}], "ticks": 80}
        first = checked(project, "destruction_preview", shot)
        again = checked(project, "destruction_preview", shot)
        assert first["checksum"] == again["checksum"], (first["checksum"], again["checksum"])
        states = {c["id"]: c["state"] for c in first["chunks"]}
        assert states[root_id] == "broken" and "dormant" not in states.values(), states
        assert "standing" in states.values(), states  # anchored bottom pieces hold
        # Area shot at the top, plus a runtime split override: a hit piece splits into smaller pieces.
        top = max(asset["chunks"][1:], key=lambda c: c["box"][4])
        split = checked(project, "destruction_preview", {
            "name": "a", "ticks": 40,
            "runtimeFracture": {"pieces": 4, "grid": 8, "maxLevel": 2, "minSize": 0.05, "bondPerFace": 5},
            "shots": [{"chunk": root_id, "amount": 1000000}, {"chunk": top["id"], "amount": 1000000}]})
        assert split["splitPieces"] >= 2, split
        area = checked(project, "destruction_preview", {"name": "a", "ticks": 20,
                                                        "shots": [{"at": [0, 0.5, 0], "radius": 2, "amount": 1000000}]})
        assert {c["state"] for c in area["chunks"]} <= {"broken", "fallen", "standing"}
        # World settings (SHATTER D9): shared gravity load, fall whole and break into Voronoi pieces on landing.
        tuned = checked(project, "destruction_preview", {
            "name": "a", "ticks": 60, "shots": [{"chunk": root_id, "amount": 1000000}],
            "settings": {"sharedLoad": True, "bendingLoad": True, "debris": {"brittle": True, "splitOnImpact": 2, "tumble": 128}}})
        assert tuned["checksum"] != first["checksum"], tuned
        assert run(project, "destruction_preview", {"name": "a", "settings": {"debris": {"tumble": 99999}}}).get("error")
        assert run(project, "destruction_preview", {"name": "a", "settings": {"nope": 1}}).get("error")
        assert run(project, "destruction_preview", {"name": "a", "ticks": 0}).get("error")
        assert run(project, "destruction_inspect", {"name": "missing"}).get("error")
    print("destruction_bake: PASS")


if __name__ == "__main__":
    main()
