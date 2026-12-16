"""liqua_* operations through the standalone MCP server (aiversemcp) on a copied game: presets, add a volume to
the open map, list/get read-back, validation errors that change nothing, headless preview (deterministic hash),
undo/redo, save and reload from disk, delete.
Usage: liqua_mcp.py MCP ENGINE"""
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

server, engine = sys.argv[1:3]


def call(name, **params):
    return "tools/call", {"name": name, "arguments": params}


def run(project, requests):
    requests = [("initialize", {"protocolVersion": "2024-11-05", "capabilities": {}, "clientInfo": {"name": "liqua", "version": "1"}}),
                ("tools/list", {})] + requests
    lines = [json.dumps(dict(jsonrpc="2.0", id=i, method=m, params=p)) for i, (m, p) in enumerate(requests)]
    proc = subprocess.run([server, "--no-editor", "--engine", engine, "--port", "0", "--game", str(project)],
                          input="\n".join(lines) + "\n", capture_output=True, text=True, encoding="utf-8", check=True, timeout=300)
    replies = {r["id"]: r["result"] for r in map(json.loads, (l for l in proc.stdout.splitlines() if l.startswith("{"))) if "id" in r}
    tools = {t["name"] for t in replies[1]["tools"]}
    want = {"liqua_presets", "liqua_list", "liqua_get", "liqua_set", "liqua_delete", "liqua_preview"}
    assert want <= tools, sorted(t for t in tools if t.startswith("liqua"))
    return [replies[i] for i in range(2, len(requests))]


def payload(reply):
    assert not reply.get("isError"), reply
    return json.loads(reply["content"][0]["text"])


def error(reply):
    assert reply.get("isError"), reply
    return reply["content"][0]["text"]


VESSEL = {"id": "vessel", "box": {"lo": [0, 0, 0], "hi": [0.8, 0.6, 0.4]},
          "materials": [{"preset": "water"}, {"preset": "lava", "coolRate": 0.3}],
          "fills": [{"lo": [0, 0, 0], "hi": [0.3, 0.3, 0.4]}],
          "emitters": [{"position": [0.7, 0.45, 0.2], "velocity": [-1, 0, 0], "radius": 0.05, "material": 1, "temperature": 1150}]}

templates = os.environ.get("AIVERSE_TEMPLATES_DIR") or str(Path.home() / ".aiverse/packages/templates")
if not (Path(templates) / "skirmish").is_dir():
    print("SKIP no skirmish template")
    sys.exit(77)
with tempfile.TemporaryDirectory() as tmp:
    project = Path(tmp) / "game"
    shutil.copytree(Path(templates) / "skirmish", project)
    mapfile = sorted(p.relative_to(project).as_posix() for p in (project / "maps").glob("*.json"))[0]
    bad = dict(VESSEL, materials=[{"preset": "glue"}])
    r = run(project, [
        call("liqua_presets"),
        call("map_open", file=mapfile),
        call("liqua_list"),
        call("liqua_set", volume=VESSEL),
        call("liqua_list"),
        call("liqua_get", id="vessel"),
        call("liqua_set", volume=bad),
        call("liqua_preview", id="vessel", seconds=0.5),
        call("liqua_preview", id="vessel", seconds=0.5),
        call("undo"),
        call("liqua_list"),
        call("redo"),
        call("map_save"),
        call("liqua_delete", id="nope"),
    ])
    presets = [p["preset"] for p in payload(r[0])["presets"]]
    assert presets == ["water", "oil", "honey", "mud", "lava"], presets
    assert payload(r[2])["volumes"] == [], r[2]
    added = payload(r[3])
    assert added["ok"] and not added["replaced"] and added["volume"]["particles"] == 288, added
    listed = payload(r[4])["volumes"]
    assert [v["id"] for v in listed] == ["vessel"] and listed[0]["materials"] == ["water", "lava"], listed
    got = payload(r[5])
    assert got["materials"][1]["coolRate"] in (0.3, "0.3") or abs(float(got["materials"][1]["coolRate"]) - 0.3) < 1e-4, got
    assert "materials[0].preset" in error(r[6])
    a, b = payload(r[7]), payload(r[8])
    assert a["steps"] == 60 and a["emitted"] > 0 and a["hash"] == b["hash"], (a, b)
    assert payload(r[10])["volumes"] == [], "undo removes the volume"
    saved = json.loads((project / mapfile).read_text(encoding="utf-8"))
    assert saved["liqua"]["volumes"][0]["id"] == "vessel", "redo + save writes the section"
    assert "no volume" in error(r[13])
    # reload from disk in a fresh server: the section round-trips, preview gives the same hash, delete works
    r2 = run(project, [call("map_open", file=mapfile), call("liqua_preview", id="vessel", seconds=0.5),
                       call("liqua_delete", id="vessel"), call("liqua_list")])
    assert payload(r2[1])["hash"] == a["hash"], "same result after save/reload"
    assert payload(r2[3])["volumes"] == []
    # open volume: no walls, removal limit; the preview reports what left the limit
    OPEN = {"id": "puddle", "bounds": "open", "box": {"lo": [0, 0, 0], "hi": [0.6, 0.6, 0.6]},
            "limit": {"lo": [-0.4, -0.5, -0.4], "hi": [1.0, 1.0, 1.0]},
            "materials": [{"preset": "water"}], "fills": [{"lo": [0, 0, 0], "hi": [0.4, 0.4, 0.4]}]}
    r3 = run(project, [call("map_open", file=mapfile), call("liqua_set", volume=OPEN),
                       call("liqua_set", volume=dict(OPEN, id="bad", limit={"lo": [0.1, 0, 0], "hi": [1, 1, 1]})),
                       call("liqua_set", volume=dict(OPEN, id="bad2", render={"walls": True})),
                       call("liqua_get", id="puddle"), call("liqua_preview", id="puddle", seconds=1.0)])
    assert payload(r3[1])["ok"], r3[1]
    assert "limit" in error(r3[2]) and "walls" in error(r3[3]), (r3[2], r3[3])
    assert payload(r3[4])["bounds"] == "open", r3[4]
    op = payload(r3[5])
    assert op["lost"] > 0, op
    print(f"liqua mcp: open volume, {op['lost']} particles removed at the limit")
    # particle zone: still pond from its level, summary shows the zone, a zone with fills is refused
    ZONE = {"id": "pond", "bounds": "open", "box": {"lo": [-1, 0, -1], "hi": [1, 1.2, 1]}, "h": 0.2,
            "limit": {"lo": [-5, -2, -5], "hi": [5, 4, 5]},
            "materials": [{"preset": "water"}], "zone": {"radius": 0.8, "depth": 0.6, "level": 1.0}}
    r4 = run(project, [call("map_open", file=mapfile), call("liqua_set", volume=ZONE),
                       call("liqua_set", volume=dict(ZONE, id="bad3", fills=[{"lo": [0, 0, 0], "hi": [0.2, 0.2, 0.2]}])),
                       call("liqua_preview", id="pond", seconds=0.5)])
    zs = payload(r4[1])
    assert zs["ok"] and zs["volume"]["zone"]["radius"] == 0.8, zs
    assert "zone" in error(r4[2]), r4[2]
    zp = payload(r4[3])
    assert zp["zoneSpawned"] > 500 and zp["particles"] * 10 >= zp["zoneSpawned"] * 9, zp
    print(f"liqua mcp: zone pond, {zp['zoneSpawned']} spawned from its level, {zp['particles']} after 0.5 s")
    print(f"liqua mcp: preset table, set/list/get, validation, preview hash {a['hash']} "
          f"({a['particles']} particles, emitted {a['emitted']}), undo/redo, save/reload, delete passed")
