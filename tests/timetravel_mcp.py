"""timetravel_* operations (time-travel debugger, docs/time-travel.md) through the standalone MCP server (aiversemcp) on
a copied game: open a recorded replay, seek forward and back (checksums match the recording at its checkpoints), read
the state with component labels and values, list inputs, find the first divergent tick against a copy of the replay
with one lost input (and the component that differs), write and compare a checksum trace, run the snapshot and save
restore checks, and path confinement.
Usage: timetravel_mcp.py MCP ENGINE HEADLESS"""
import json
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile

server, engine, headless = sys.argv[1:4]
TOOLS = {"timetravel_open", "timetravel_status", "timetravel_seek", "timetravel_state", "timetravel_commands",
         "timetravel_find_divergence", "timetravel_trace_write", "timetravel_trace_compare", "timetravel_restore_check",
         "timetravel_close"}


def call(name, **params):
    return "tools/call", {"name": name, "arguments": params}


def run(project, requests):
    requests = [("initialize", {"protocolVersion": "2024-11-05", "capabilities": {}, "clientInfo": {"name": "timetravel", "version": "1"}}),
                ("tools/list", {})] + requests
    lines = [json.dumps(dict(jsonrpc="2.0", id=i, method=m, params=p)) for i, (m, p) in enumerate(requests)]
    proc = subprocess.run([server, "--no-editor", "--engine", engine, "--port", "0", "--game", str(project)],
                          input="\n".join(lines) + "\n", capture_output=True, text=True, encoding="utf-8", check=True, timeout=600)
    replies = {r["id"]: r["result"] for r in map(json.loads, (l for l in proc.stdout.splitlines() if l.startswith("{"))) if "id" in r}
    tools = {t["name"] for t in replies[1]["tools"]}
    assert TOOLS <= tools, sorted(t for t in tools if t.startswith("timetravel"))
    return [replies[i] for i in range(2, len(requests))]


def payload(reply):
    assert not reply.get("isError"), reply
    return json.loads(reply["content"][0]["text"])


def error(reply):
    assert reply.get("isError"), reply
    return reply["content"][0]["text"]


def drop_one_input(src, dst, min_tick=100):
    """Copy a replay (engine/sim/Replay.cpp layout) without its first unit command at or after min_tick."""
    b = Path(src).read_bytes()
    p = 8
    for _ in range(3):   # module, rules, map
        n = struct.unpack_from("<I", b, p)[0]; p += 4 + n
    p += 8 + 8 + 4 + 4 + 4 + 8 + 4   # dataHash seed tickRate inputDelay endTick finalChecksum checksumInterval
    count_at = p
    count = struct.unpack_from("<I", b, p)[0]; p += 4
    dropped = None
    for _ in range(count):
        start = p
        tick, _player, flags, _type, _seq, units = struct.unpack_from("<IBBHII", b, p); p += 16
        p += 8 * units + 8 + 24 + 8
        if flags & 2:
            na = struct.unpack_from("<I", b, p)[0]; p += 4 + 8 * na
        if dropped is None and tick >= min_tick and units > 0:
            dropped = (start, p, tick)
    assert dropped, "no unit command to drop"
    out = bytearray(b[:dropped[0]] + b[dropped[1]:])
    struct.pack_into("<I", out, count_at, count - 1)
    Path(dst).write_bytes(bytes(out))
    return dropped[2]


templates = os.environ.get("AIVERSE_TEMPLATES_DIR") or str(Path.home() / ".aiverse/packages/templates")
with tempfile.TemporaryDirectory() as tmp:
    project = Path(tmp) / "game"
    shutil.copytree(Path(templates) / "skirmish", project)
    (project / "replays").mkdir()
    subprocess.run([headless, "--project", str(project), "--seed", "3", "--max-seconds", "40", "--quiet",
                    "--record", str(project / "replays" / "m.rpl")], check=True, capture_output=True, timeout=300)
    lost_tick = drop_one_input(project / "replays" / "m.rpl", project / "replays" / "lost.rpl")
    r = run(project, [
        call("timetravel_status"),                                                        # 0
        call("timetravel_open", replay="replays/m.rpl"),                                  # 1
        call("timetravel_seek", tick=400),                                                # 2
        call("timetravel_seek", tick=40),                                                 # 3
        call("timetravel_seek", delta=-1),                                                # 4
        call("timetravel_seek", tick=600),                                                # 5
        call("timetravel_state", detail=2, filter="game.unit", limit=5),                  # 6
        call("timetravel_state", detail=1, limit=500, maxValues=0),                       # 7
        call("timetravel_commands", **{"from": 0, "to": 800, "limit": 5}),                # 8
        call("timetravel_trace_write", out="replays/m.trace", to=500),                    # 9
        call("timetravel_open", replay="replays/m.rpl", compare="replays/lost.rpl"),      # 10
        call("timetravel_find_divergence", stride=32),                                    # 11
        call("timetravel_open", replay="replays/m.rpl", compare="replays/m.rpl"),         # 12
        call("timetravel_find_divergence", stride=50, to=500),                            # 13
        call("timetravel_open", replay="replays/lost.rpl"),                               # 14
        call("timetravel_trace_compare", trace="replays/m.trace", reportOut="desync/here.desync"),  # 15
        call("timetravel_restore_check", replay="replays/m.rpl", kind="snapshot", every=100, window=10, to=600),  # 16
        call("timetravel_restore_check", replay="replays/m.rpl", kind="save", every=200, window=10, to=600),      # 17
        call("timetravel_trace_write", out="/tmp/x.trace"),                               # 18
        call("timetravel_open", replay="../outside.rpl"),                                 # 19
        call("timetravel_close"),                                                         # 20
        call("timetravel_seek", tick=3),                                                  # 21
    ])
    assert payload(r[0])["open"] is False
    opened = payload(r[1])
    assert opened["open"] and opened["tick"] == 0 and opened["endTick"] >= 800, opened
    tl = opened["timeline"]
    assert tl["commands"] > 0 and tl["checkpoints"] and tl["commandTicks"], tl
    at400, at40, at39, at600 = (payload(x) for x in r[2:6])
    assert at400["tick"] == 400 and at400["matchesRecording"] is True, at400
    assert at40["tick"] == 40 and at40["matchesRecording"] is True, at40     # back through keyframes
    assert at39["tick"] == 39 and "recordedChecksum" not in at39, at39
    assert at600["tick"] == 600 and at600["matchesRecording"] is True and at600["keyframes"] >= 6, at600
    state = payload(r[6])
    assert state["tick"] == 600 and state["total"] > 0 and len(state["sections"]) <= 5, state["total"]
    unit = next(x for x in state["sections"] if x["section"] == "game.unit")   # "game.units" (the count) also matches
    assert unit["section"] == "game.unit" and unit["id"] >= 0 and unit["valueCount"] > 5, unit
    components = {v.get("component") for v in unit["values"]}
    assert {"Unit", "Owner", "Transform"} <= components, components
    coarse = payload(r[7])
    names = [s["section"] for s in coarse["sections"]]
    assert names[0] == "sim.tick" and "game.units" in names and "game.unit" not in names, names
    assert all(s["values"] == [] for s in coarse["sections"])
    cmds = payload(r[8])
    assert cmds["total"] > 0 and len(cmds["commands"]) <= 5 and cmds["commands"][0]["player"] >= 1, cmds
    trace = payload(r[9])
    assert trace["ok"] and trace["startTick"] == 0 and trace["ticks"] == 501, trace
    assert (project / "replays" / "m.trace").stat().st_size > 501 * 8

    div = payload(r[11])
    assert div["comparable"] and div["diverged"], div
    assert lost_tick <= div["tick"] <= lost_tick + 2 and div["lastEqualTick"] == div["tick"] - 1, (lost_tick, div)
    assert div["checksumA"] != div["checksumB"] and div["differingSections"] > 0, div
    assert any(s.get("component") for s in div["sections"]), div["sections"]
    assert div["status"]["tick"] == div["tick"] and div["status"]["compare"]["equal"] is False, div["status"]
    same = payload(r[13])
    assert same["comparable"] and not same["diverged"] and same["tick"] == 500, same
    tr = payload(r[15])
    assert tr["comparable"] and tr["diverged"] and tr["tick"] == div["tick"], (tr, div["tick"])
    assert tr["report"] == "desync/here.desync" and (project / "desync" / "here.desync").is_file(), tr
    snap = payload(r[16])
    assert snap["ok"] and snap["restores"] == 6 and snap["checkedTicks"] == 60, snap
    save = payload(r[17])
    assert save["ok"] and save["restores"] == 3, save
    assert "project-relative" in error(r[18])
    assert "escapes" in error(r[19]) or "project-relative" in error(r[19])
    assert payload(r[20])["open"] is False
    assert "open a replay" in error(r[21])
    print("timetravel_mcp: ok — replay", opened["endTick"], "ticks; lost input at", lost_tick, "-> first divergence at tick",
          div["tick"], "in", div["differingSections"], "section(s):", div["sections"][0])
