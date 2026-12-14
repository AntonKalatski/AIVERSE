"""lockstep_* operations through the standalone MCP server (aiversemcp) on a copied game: the project's multiplayer
mode (refusal without an explicit deterministic numeric mode, setDeterministic, read-back from game.json), replay
verification of a real recorded match, desync reports at a tick and their diff, and path confinement.
Usage: lockstep_mcp.py MCP ENGINE HEADLESS"""
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

server, engine, headless = sys.argv[1:4]


def call(name, **params):
    return "tools/call", {"name": name, "arguments": params}


def run(project, requests):
    requests = [("initialize", {"protocolVersion": "2024-11-05", "capabilities": {}, "clientInfo": {"name": "lockstep", "version": "1"}}),
                ("tools/list", {})] + requests
    lines = [json.dumps(dict(jsonrpc="2.0", id=i, method=m, params=p)) for i, (m, p) in enumerate(requests)]
    proc = subprocess.run([server, "--no-editor", "--engine", engine, "--port", "0", "--game", str(project)],
                          input="\n".join(lines) + "\n", capture_output=True, text=True, encoding="utf-8", check=True, timeout=300)
    replies = {r["id"]: r["result"] for r in map(json.loads, (l for l in proc.stdout.splitlines() if l.startswith("{"))) if "id" in r}
    tools = {t["name"] for t in replies[1]["tools"]}
    want = {"lockstep_project_get", "lockstep_project_set", "lockstep_replay_verify", "lockstep_desync_report", "lockstep_desync_diff"}
    assert want <= tools, sorted(t for t in tools if t.startswith("lockstep"))
    return [replies[i] for i in range(2, len(requests))]


def payload(reply):
    assert not reply.get("isError"), reply
    return json.loads(reply["content"][0]["text"])


def error(reply):
    assert reply.get("isError"), reply
    return reply["content"][0]["text"]


templates = os.environ.get("AIVERSE_TEMPLATES_DIR") or str(Path.home() / ".aiverse/packages/templates")
with tempfile.TemporaryDirectory() as tmp:
    project = Path(tmp) / "game"
    shutil.copytree(Path(templates) / "skirmish", project)
    (project / "replays").mkdir()
    subprocess.run([headless, "--project", str(project), "--seed", "3", "--max-seconds", "60", "--quiet",
                    "--record", str(project / "replays" / "m.rpl")], check=True, capture_output=True, timeout=300)
    r = run(project, [
        call("lockstep_project_get"),
        call("lockstep_project_set", mode="lockstep"),
        call("lockstep_project_get"),
        call("lockstep_project_set", mode="lockstep", setDeterministic=True),
        call("lockstep_project_set", mode="authoritative"),
        call("lockstep_replay_verify", path="replays/m.rpl"),
        call("lockstep_desync_report", replay="replays/m.rpl", tick=400, out="desync/a.desync", label="A"),
        call("lockstep_desync_report", replay="replays/m.rpl", tick=400, out="desync/b.desync", label="B", detail=1),
        call("lockstep_desync_report", replay="replays/m.rpl", tick=420, out="desync/c.desync"),
        call("lockstep_desync_diff", a="desync/a.desync", b="desync/a.desync"),
        call("lockstep_desync_diff", a="desync/a.desync", b="desync/c.desync"),
        call("lockstep_desync_diff", a="desync/a.desync", b="desync/b.desync"),
        call("lockstep_replay_verify", path="../outside.rpl"),
        call("lockstep_desync_report", replay="replays/m.rpl", out="/tmp/abs.desync"),
        call("lockstep_desync_report", replay="replays/m.rpl", out="\\tmp\\abs.desync"),   # rooted on Windows
    ])
    first = payload(r[0])
    assert first["ok"] and first["mode"] == "none" and first["numericMode"] == "float" and not first["numericModeSet"], first
    # The build's own mode (AIVERSE_NUMERIC_MODE): lockstep sessions exist only in a deterministic build.
    assert first["buildNumericMode"] in ("deterministic", "float"), first
    assert first["lockstepInThisBuild"] is (first["buildNumericMode"] == "deterministic"), first
    refused = json.loads(error(r[1]))   # ok=false is reported as an MCP error with the reason
    assert refused["ok"] is False and "explicitly" in refused["error"], refused
    unchanged = payload(r[2])
    assert unchanged["mode"] == "none", unchanged   # a refusal changes nothing
    chosen = payload(r[3])
    assert chosen["ok"] and chosen["mode"] == "lockstep" and chosen["numericMode"] == "deterministic" and chosen["numericModeSet"], chosen
    server_mode = payload(r[4])
    assert server_mode["ok"] and server_mode["mode"] == "authoritative" and server_mode["numericMode"] == "deterministic", server_mode
    text = (project / "game.json").read_text(encoding="utf-8")
    assert '"authoritative"' in text and '"deterministic"' in text, text[:400]
    verified = payload(r[5])
    assert verified["ok"] and verified["checkpoints"] > 0 and verified["ticks"] == verified["endTick"], verified
    a, b, c = payload(r[6]), payload(r[7]), payload(r[8])
    assert a["ok"] and a["tick"] == 400 and b["tick"] == 400 and c["tick"] == 420 and a["sections"] > b["sections"], (a, b)
    same = payload(r[9])
    assert same["comparable"] and not same["checksumsDiffer"] and same["differingSections"] == 0, same
    later = payload(r[10])
    assert not later["comparable"] and "ticks" in later["problem"], later
    detail = payload(r[11])   # same state, detail 2 vs detail 1: no checksum difference, only section layout
    assert detail["comparable"] and not detail["checksumsDiffer"], detail
    assert "escapes" in error(r[12])
    assert "project-relative" in error(r[13]) and "project-relative" in error(r[14]), (error(r[13]), error(r[14]))
    print("lockstep_mcp: ok (verify %d ticks / %d checkpoints, %d sections at tick 400)" % (verified["ticks"], verified["checkpoints"], a["sections"]))
