"""playtest_* operations through the standalone MCP server (aiversemcp) on a copied game (docs/playtest.md): bots play
the open map over seeds, the report, frames and replays land in the project-relative output folder, the replay verifies
through lockstep_replay_verify, playtest_report_get reads it back, and paths outside the project are refused.
Usage: playtest_mcp.py MCP ENGINE"""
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
    requests = [("initialize", {"protocolVersion": "2024-11-05", "capabilities": {}, "clientInfo": {"name": "playtest", "version": "1"}}),
                ("tools/list", {})] + requests
    lines = [json.dumps(dict(jsonrpc="2.0", id=i, method=m, params=p)) for i, (m, p) in enumerate(requests)]
    proc = subprocess.run([server, "--no-editor", "--engine", engine, "--port", "0", "--game", str(project)],
                          input="\n".join(lines) + "\n", capture_output=True, text=True, encoding="utf-8", check=True, timeout=600)
    replies = {r["id"]: r["result"] for r in map(json.loads, (l for l in proc.stdout.splitlines() if l.startswith("{"))) if "id" in r}
    tools = {t["name"] for t in replies[1]["tools"]}
    assert {"playtest_run", "playtest_report_get"} <= tools, sorted(t for t in tools if t.startswith("playtest"))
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
    before = {p.relative_to(project).as_posix(): p.read_bytes() for p in project.rglob("*") if p.is_file()}
    r = run(project, [
        call("playtest_run", runs=2, seed=3, seconds=600, stuckSeconds=30),
        call("playtest_report_get"),
        call("playtest_run", out="../escape"),
        call("playtest_report_get", out="nowhere"),
    ])
    first = payload(r[0])
    assert first["ok"] is True and first["out"] == "playtest/latest", first
    assert len(first["runs"]) == 2 and [x["seed"] for x in first["runs"]] == [3, 4], first["runs"]
    out = project / "playtest/latest"
    for name in ("report.html", "report.md", "summary.json"):
        assert (out / name).is_file(), name
    assert {s["slot"] for s in first["slots"]} == {1, 2}, first["slots"]
    for run_ in first["runs"]:
        assert run_["class"] in ("win", "draw", "timeout"), run_
        assert (project / run_["replay"]).stat().st_size > 16, run_
        for i in run_["incidents"]:
            if "frame" in i:
                assert (project / i["frame"]).read_bytes()[:4] == b"\x89PNG", i
    again = payload(r[1])
    assert again["summary"] == first["summary"] and len(again["runs"]) == 2, again
    assert "project" in error(r[2]) or "escapes" in error(r[2])
    assert "no playtest report" in error(r[3]) or "project" in error(r[3])
    # game data untouched; the replay of the first run verifies
    changed = [k for k, v in before.items() if not (project / k).is_file() or (project / k).read_bytes() != v]
    assert not changed, changed   # (opening the game may add the server's own cache / project file; game data stays as it was)
    v = payload(run(project, [call("lockstep_replay_verify", path=first["runs"][0]["replay"])])[0])
    assert v["ok"] is True, v
    print("playtest_mcp: OK", first["summary"])
