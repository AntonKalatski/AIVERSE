"""Exercise map contacts through the actor host's validated MCP operations."""
import copy
import json
from pathlib import Path
import subprocess
import sys
import tempfile


def check(binary, root):
    scene = {"players": [{"team": 1}, {"team": 2}], "spawns": [[0, 0.8, 0], [-5, 0.01, -5]],
             "colliders": [{"id": 1, "min": [-100, -2, -100], "max": [100, 0, 100]},
                           {"id": 2, "min": [-2, 0, 0.35], "max": [2, 2.5, 3]}]}
    for name, data in (("game", {"module": "actor", "rules": "rules.json", "maps": [{"file": "map.json"}]}),
                       ("map", scene), ("rules", {"actor": {}, "locomotion": {}})):
        (root / (name + ".json")).write_text(json.dumps(data))
    edit = copy.deepcopy(scene)
    edit["colliders"][1]["ledge"] = True
    edit["nereidWater"] = {"surfaces": [{"kind": "pool", "halfExtents": [2, 2],
                                         "center": [8, 0, 0], "surfaceY": 2, "bottomY": 0}]}
    bad = copy.deepcopy(edit)
    bad["colliders"][1]["ledge"] = "yes"
    dry = copy.deepcopy(edit)
    dry["nereidWater"]["surfaces"][0]["bottomY"] = 3
    commands = [("mcp_registry", {}), ("open_game", {"game": str(root)}), ("actor_get", {}),
                ("actor_set", {"map": bad}), ("actor_set", {"map": dry}), ("actor_get", {}),
                ("actor_set", {"map": edit}), ("actor_get", {}), ("undo", {}), ("actor_get", {}),
                ("redo", {}), ("map_save", {}), ("open_game", {"game": str(root)}), ("actor_get", {})]
    requests = [{"id": 1, "method": "initialize", "params": {"protocolVersion": "2024-11-05",
                 "capabilities": {}, "clientInfo": {"name": "contacts", "version": "1"}}},
                {"method": "notifications/initialized", "params": {}},
                {"id": 2, "method": "tools/list", "params": {}}]
    for i, (name, args) in enumerate(commands):
        requests.append({"id": i + 3, "method": "tools/call", "params": {"name": name, "arguments": args}})
    payload = "".join(json.dumps(dict(req, jsonrpc="2.0")) + "\n" for req in requests)
    proc = subprocess.run([binary, "--no-editor", "--port", "0", "--engine", str(Path(__file__).resolve().parents[2])],
                          input=payload, text=True, capture_output=True, timeout=90, check=True)
    replies = {r["id"]: r for r in map(json.loads, proc.stdout.splitlines()) if "id" in r}
    assert {"actor_get", "actor_set"} <= {t["name"] for t in replies[2]["result"]["tools"]}
    for i, (name, _) in enumerate(commands):
        result = replies[i + 3]["result"]
        assert bool(result.get("isError")) == (i in (3, 4)), (i, name, str(result)[:300])
        if name == "actor_get":
            assert json.loads(result["content"][0]["text"])["map"] == (edit if i in (7, 13) else scene), i
    assert json.loads((root / "map.json").read_text()) == edit
    print("PASS actor map contacts: invalid edits atomic, read-back, undo/redo, save/reopen")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="actor-contacts-") as tmp:
        check(sys.argv[1], Path(tmp).resolve())
