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
    # The template permits comments. Keep the rest of the map byte-for-byte.
    original = (project / mapfile).read_text(encoding="utf-8-sig")
    assert original.lstrip().startswith("{") and '"nereidWater"' not in original
    water = {"surfaces":[{"id":17,"kind":"lake","shape":"box","center":[0.25,0,0.125],"halfExtents":[0.25,0.125],"surfaceY":0.1,"bottomY":-1}]}
    (project / mapfile).write_text(original.replace("{", '{"nereidWater":' + json.dumps(water) + ",", 1), encoding="utf-8")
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
    flip = {"id": "jet", "box": {"lo": [0, 0, 0], "hi": [0.6, 0.5, 0.4]},
            "materials": [{"preset": "water"}], "fills": [{"lo": [0, 0, 0], "hi": [0.2, 0.4, 0.4]}]}
    rf = run(project, [call("map_open", file=mapfile), call("liqua_list"),
                       call("liqua_preview", volume=flip, solver="flip", seconds=0.1),
                       call("liqua_preview", volume=flip, solver="flip", seconds=0.1),
                       call("liqua_preview", volume=flip, solver="pbf", seconds=0.1),
                       call("liqua_preview", volume=flip, solver="bad", seconds=0.1),
                       call("liqua_preview", volume=flip, solver="flip", seconds=2),
                       call("liqua_preview", volume=dict(flip, bounds="open"), solver="flip", seconds=0.1),
                       call("liqua_list")])
    sample = payload(rf[2])
    assert sample == payload(rf[3]) and sample["solver"] == "flip" and sample["particles"] > 0, sample
    assert sample["hash"] != payload(rf[4])["hash"] and sample["particles"] == payload(rf[4])["particles"]
    assert all(error(r) for r in rf[5:8]) and payload(rf[1]) == payload(rf[8])
    print("liqua mcp: repeatable FLIP, PBF comparison, bounds and invalid solver passed")
    saved = run(project, [call("map_open", file=mapfile),
                          call("liqua_set", volume=dict(flip, solver="flip")),
                          call("liqua_get", id="jet"), call("undo"), call("liqua_get", id="jet"),
                          call("redo"), call("map_save")])
    assert payload(saved[2])["solver"] == "flip" and error(saved[4]), saved
    reopened = run(project, [call("map_open", file=mapfile), call("liqua_preview", id="jet", seconds=0.1),
                             call("liqua_preview", id="jet", solver="pbf", seconds=0.1),
                             call("liqua_set", volume=dict(flip, solver="flip", bounds="open")),
                             call("liqua_set", volume=dict(flip, solver="flip", materials=[{"preset": "oil"}])),
                             call("liqua_get", id="jet")])
    assert payload(reopened[1]) == sample and payload(reopened[2])["solver"] == "pbf"
    assert error(reopened[3]) and error(reopened[4]) and payload(reopened[5])["solver"] == "flip"
    print("liqua mcp: saved FLIP, undo, redo, reload, preview override, invalid scenes passed")
    affine = run(project, [call("map_open", file=mapfile),
                           call("liqua_set", volume=dict(flip, solver="apic")), call("map_save")])
    assert payload(affine[1])["volume"]["solver"] == "apic"
    apic = run(project, [call("map_open", file=mapfile), call("liqua_get", id="jet"),
                         call("liqua_preview", id="jet", seconds=0.1),
                         call("liqua_preview", id="jet", seconds=0.1),
                         call("liqua_preview", id="jet", solver="flip", seconds=0.1)])
    assert payload(apic[1])["solver"] == "apic" and payload(apic[2]) == payload(apic[3])
    assert payload(apic[2])["solver"] == "apic" and payload(apic[2])["hash"] != sample["hash"]
    assert payload(apic[4])["hash"] == sample["hash"]
    print("liqua mcp: APIC save, reopen, repeatable preview and FLIP override passed")
    mesh = dict(flip, solver="apic", render={"surface": "mesh", "walls": True})
    changed = run(project, [call("map_open", file=mapfile), call("liqua_set", volume=mesh),
                            call("liqua_set", volume=dict(mesh, id="other")),
                            call("liqua_set", volume=dict(mesh, render={"surface": False})),
                            call("liqua_set", volume=dict(mesh, solver="pbf", materials=[{"preset": "mud"}])),
                            call("liqua_set", volume=dict(OPEN, render={"surface": "mesh"})),
                            call("liqua_get", id="jet"), call("undo"), call("liqua_get", id="jet"),
                            call("redo"), call("map_save")])
    assert payload(changed[1])["volume"]["surface"] == "mesh"
    assert all("render.surface" in error(r) for r in changed[2:6])
    assert payload(changed[6])["render"] == mesh["render"] and "render" not in payload(changed[8])
    check_mesh = run(project, [call("map_open", file=mapfile), call("liqua_get", id="jet"),
                               call("liqua_preview", id="jet", seconds=0.1)])
    assert payload(check_mesh[1])["render"] == mesh["render"]
    assert payload(check_mesh[2])["surface"] == "mesh" and payload(check_mesh[2])["hash"] == payload(apic[2])["hash"]
    print("liqua mcp: mesh selection, validation, undo, redo, save, reopen and solver hash passed")
    sluice = {"id":"sluice","box":{"lo":[0,0,0],"hi":[0.6,0.5,0.4]},"gravity":[0,0,0],"fills":[{"lo":[0,0,0],"hi":[0.2,0.2,0.2]}],"flood":{"surfaceId":17,"gridCm":25,"cells":[[0,0,0],[1,0,-2]],"ports":[{"kind":"inflow","x":0,"z":0,"maxCmPerTick":6,"maxIntake":25,"lipCm":25},{"kind":"outflow","x":1,"z":0,"maxCmPerTick":1,"jetCmPerSec":20}]}}
    flood = sluice["flood"]
    ports = flood["ports"]
    invalid_grids = [dict(flood, surfaceId=55), dict(flood, gridCm=10.4), dict(flood, gridCm=0),
                     dict(flood, cells=flood["cells"][::-1]), dict(flood, ports=[ports[0], ports[0]]),
                     dict(flood, ports=[dict(ports[0], x=2)]), dict(flood, ports=[ports[1]])]
    edits = run(project, [call("map_open", file=mapfile), call("liqua_set", volume=sluice)] +
                [call("liqua_set", volume=dict(sluice, flood=g)) for g in invalid_grids] +
                [call("liqua_set", volume=dict(sluice, id="other")), call("liqua_get", id="sluice"),
                 call("undo"), call("liqua_get", id="sluice"), call("redo"), call("map_save")])
    assert payload(edits[1])["volume"]["floodPorts"] == 2 and all("flood" in error(x) for x in edits[2:-5])
    assert error(edits[-3])
    flow = run(project, [call("map_open", file=mapfile), call("liqua_get", id="sluice"),
                        call("liqua_preview", id="sluice", seconds=0.1), call("liqua_preview", id="sluice", seconds=0.1),
                        call("liqua_get", id="sluice")])
    assert payload(flow[1]) == payload(edits[-5]) == payload(flow[-1]) and payload(flow[2]) == payload(flow[3])
    counts = payload(flow[2])["flood"]
    assert counts["taken"] > 0 and counts["released"] > 0 and counts["movedCm"] > 0
    assert (counts["waterCm"] + counts["externalCm"]) * 625000 + counts["carryMm3"] + payload(flow[2])["particles"] * 125000 == 8000000
    print("liqua mcp: flood validation, undo, redo, reload, routing and volume passed")
    lattice = {"size": [9, 5, 3], "steps": 1, "source": [2, 2, 1], "probe": [3, 2, 1], "solid": [[4, 2, 1]]}
    r5 = run(project, [call("map_open", file=mapfile), call("liqua_list"),
                       call("liqua_preview", lattice=lattice), call("liqua_preview", lattice=lattice),
                       call("liqua_preview", lattice=dict(lattice, source=[4, 2, 1])),
                       call("liqua_preview", lattice=dict(lattice, size=[128, 128, 128])),
                       call("liqua_preview", lattice=dict(lattice, probe=[3.5, 1, 1])),
                       call("liqua_preview", lattice=lattice, seconds=1), call("liqua_list")])
    sample = payload(r5[2])
    assert sample == payload(r5[3]) and sample["solver"] == "D3Q19"
    assert sample["velocity"][0] > 0 and abs(float(sample["mass"]) - 134.1) < 1e-4, sample
    assert all("lattice" in error(r) for r in r5[4:8])
    assert payload(r5[1]) == payload(r5[8]), "preview must leave the map unchanged"
    trace = run(project, [call("liqua_preview", lattice=dict(lattice, smoke=1)),
                          call("liqua_preview", lattice=dict(lattice, smoke=-1)),
                          call("liqua_preview", lattice=dict(lattice, smoke=2))])
    smoke = payload(trace[0])
    assert smoke["smoke"] > 0 and smoke["smokeMass"] == 1 and smoke["hash"] != sample["hash"]
    assert error(trace[1]) and error(trace[2])
    print("liqua mcp: passive smoke reaches probe and preserves total mass")
    print("liqua mcp: bounded lattice flow, deterministic hash, probe, invalid inputs and no map mutation passed")
    print(f"liqua mcp: zone pond, {zp['zoneSpawned']} spawned from its level, {zp['particles']} after 0.5 s")
    print(f"liqua mcp: preset table, set/list/get, validation, preview hash {a['hash']} "
          f"({a['particles']} particles, emitted {a['emitted']}), undo/redo, save/reload, delete passed")
