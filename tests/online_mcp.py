"""online_* operations through the standalone MCP server (aiversemcp) on a copied game: the game.json online block
(validation, https rule, read-back, removal), the reference server configuration written from the project (lockstep
queues refused without an explicit deterministic numeric mode, boards, the meta service file), read-back, path
confinement, and the written config accepted by tools/online/server.py's own validator.
Usage: online_mcp.py MCP ENGINE"""
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

server, engine = sys.argv[1:3]
sys.path.insert(0, str(Path(engine) / 'tools/online'))
import server as online_server  # noqa: E402  (tools/online/server.py)


def call(name, **params):
    return "tools/call", {"name": name, "arguments": params}


def run(project, requests):
    requests = [("initialize", {"protocolVersion": "2024-11-05", "capabilities": {}, "clientInfo": {"name": "online", "version": "1"}}),
                ("tools/list", {})] + requests
    lines = [json.dumps(dict(jsonrpc="2.0", id=i, method=m, params=p)) for i, (m, p) in enumerate(requests)]
    proc = subprocess.run([server, "--no-editor", "--engine", engine, "--port", "0", "--game", str(project)],
                          input="\n".join(lines) + "\n", capture_output=True, text=True, encoding="utf-8", check=True, timeout=120)
    replies = {r["id"]: r["result"] for r in map(json.loads, (l for l in proc.stdout.splitlines() if l.startswith("{"))) if "id" in r}
    tools = {t["name"] for t in replies[1]["tools"]}
    want = {"online_project_get", "online_project_set", "online_server_config_set", "online_server_config_get"}
    assert want <= tools, sorted(t for t in tools if t.startswith("online"))
    return [replies[i] for i in range(2, len(requests))]


def payload(reply):
    assert not reply.get("isError"), reply
    return json.loads(reply["content"][0]["text"])


def error(reply):
    assert reply.get("isError"), reply
    return reply["content"][0]["text"]


queue = {"id": "duel", "mode": "lockstep", "teams": 2, "teamSize": 1, "board": "rating",
         "servers": [{"address": "play.example.com:27017", "control": "10.0.0.5:27018"}],
         "map": {"file": "maps/duel.json", "dataHash": "1f", "slotTeams": [1, 2]}}
boards = [{"id": "rating", "update": "latest"}, {"id": "arcade", "update": "best", "clientScores": True}]
templates = os.environ.get("AIVERSE_TEMPLATES_DIR") or str(Path.home() / ".aiverse/packages/templates")
with tempfile.TemporaryDirectory() as tmp:
    project = Path(tmp) / "game"
    shutil.copytree(Path(templates) / "skirmish", project)
    r = run(project, [
        call("online_project_get"),
        call("online_project_set", url="http://play.example.com"),
        call("online_project_set", url="https://play.example.com", protocol=4, map="duel", autoJoin=False),
        call("online_project_get"),
        call("online_server_config_set", queues=[queue], leaderboards=boards),
        call("lockstep_project_set", mode="lockstep", setDeterministic=True),
        call("online_server_config_set", queues=[queue, dict(queue, id="coop", mode="authoritative", board="")],
             leaderboards=boards, saves={"slots": 4, "maxBytes": 65536}, parties={"maxSize": 4},
             voice={"relays": ["voice.example.com:27030"], "ticketMinutes": 120}),
        call("online_server_config_get"),
        call("online_server_config_set", queues=[dict(queue, board="missing")], leaderboards=boards),
        call("online_server_config_set", queues=[], leaderboards=[], dir="../outside"),
        call("online_project_set", url=""),
        call("online_project_get"),
        call("online_server_config_set", queues=[], leaderboards=[], voice={"relays": ["voice.example.com:27030"]}),
    ])
    first = payload(r[0])
    assert first["ok"] and not first["configured"], first
    assert "https" in error(r[1])                                                   # ok=false: refused, nothing saved
    after = payload(r[3])
    assert after["configured"] and after["online"] == {"url": "https://play.example.com", "protocol": 4, "map": "duel", "autoJoin": False}, after
    assert after["compatibilityKey"].startswith(json.load(open(project / "game.json")).get("version", "0") + "|protocol:4|map:duel"), after
    assert "lockstep" in error(r[4]) and "deterministic" in error(r[4])            # refused before the mode is explicit
    written = payload(r[6])
    assert written["ok"] and written["queues"] == 2 and written["leaderboards"] == 2 and "serve --config online/online.json" in written["serve"], written
    got = payload(r[7])
    cfg = got["config"]
    assert cfg["game"] == json.load(open(project / "game.json"))["id"] and cfg["saves"] == {"slots": 4, "maxBytes": 65536}
    assert cfg["queues"][0]["allocate"]["map"]["slotTeams"] == [1, 2] and cfg["queues"][1]["mode"] == "authoritative"
    assert got["metaConfig"]["boards"] == {"rating": {"update": "latest"}, "arcade": {"update": "best"}}, got["metaConfig"]
    assert cfg["parties"] == {"maxSize": 4} and cfg["voice"] == {"relays": ["voice.example.com:27030"], "ticketMinutes": 120}, cfg
    assert "--voice-tool aiverse_voicerelay" in written["serve"], written
    online_server.parse_config(cfg)                                                  # the reference server accepts it
    assert "board missing" in error(r[8])
    assert "escapes" in error(r[9]) or "project-relative" in error(r[9])
    assert payload(r[11])["configured"] is False
    assert json.load(open(project / "game.json")).get("online", {}) == {}
    assert "voice needs parties" in error(r[12])
    print("online_mcp: ok (project block, https rule, lockstep refusal, parties and voice, config written and accepted by server.py)")
