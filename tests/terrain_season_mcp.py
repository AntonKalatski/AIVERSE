"""Standalone seasonal terrain operations on an isolated project, including persistence."""
import json
from pathlib import Path
import subprocess
import sys
import tempfile


def fixture(game):
    (game / "maps").mkdir(parents=True)
    data = {
        "game.json": {"name": "Frozen lake", "module": "game", "rules": "rules.json",
                      "maps": [{"file": "maps/lake.json"}], "terrain": {"water": "bodies"}},
        "rules.json": {"types": {"marker": {}}, "fields": {
            "snow": {"type": "int", "min": 0, "max": 100, "default": 50},
            "ice": {"type": "int", "min": 0, "max": 100, "default": 50},
            "team": {"type": "int", "perPlayer": True}},
            "terrain": {"cover": {"level": "physis", "ice": {"top": 2.5}}}},
        "maps/lake.json": {"name": "Lake", "size": [32, 32], "players": [{}, {}],
                           "terrain": {"rows": ["." * 16 + "~" * 16] * 32}},
    }
    for file, value in data.items():
        (game / file).write_text(json.dumps(value), encoding="utf-8")


def verify(server, engine, game):
    proc = subprocess.Popen([server, "--no-editor", "--port", "0", "--engine", engine, "--game", str(game)],
                            stdin=subprocess.PIPE, stdout=subprocess.PIPE, encoding="utf-8")

    def call(op, reject=False, **params):
        request = dict(jsonrpc="2.0", id=1, method="tools/call", params={"name": op, "arguments": params})
        print(json.dumps(request), file=proc.stdin, flush=True)
        for line in proc.stdout:
            if not line.startswith("{"):
                continue
            reply = json.loads(line)["result"]
            assert bool(reply.get("isError")) == reject, op
            if not reject:
                return json.loads(reply["content"][0]["text"])
            return
        raise AssertionError("MCP exited before replying")

    try:
        read = "terrain_season_get"
        edit = "terrain_season_set"
        baseline = call(read)
        assert sorted(baseline["fields"]) == ["ice", "snow"]
        assert baseline["cover"]["level"] == "physis"
        before = (game / "game.json").read_bytes()
        for bad in [{}, {"snowField": "unknown"}, {"iceField": "team"}, {"iceMode": "bad"},
                    {"snowLift": 3}, {"floodMax": -1}, {"snowMode": "amount", "floodMax": 11}]:
            call(edit, reject=True, **bad)
            assert call(read) == baseline and (game / "game.json").read_bytes() == before
        saved = call(edit, snowField="snow", iceField="ice", snowMode="amount", iceMode="physis",
                     snowLift=0.25, floodMax=1)
        assert saved == call(read)
        assert saved["cover"]["field"] == "snow" and saved["cover"]["level"] == "amount"
        assert saved["cover"]["ice"] == {"field": "ice", "level": "physis", "top": 2.5}
        assert saved["water"]["mode"] == "bodies" and saved["water"]["floodMax"] == 1
        for direction, state in [("undo", baseline), ("redo", saved)]:
            version = call("project_history_status")["version"]
            call("project_history_step", direction=direction, expectedVersion=version)
            assert call(read) == state
        call("field_paint", id="snow", x=1, z=1, radius=0, value=75)
        call("map_save")
        call("open_game", game=str(game))
        assert call(read) == saved
        assert call("field_get", id="snow", rect=[1, 1, 1, 1])["rows"] == [[75]]
        assert call(edit, iceField="")["cover"]["ice"]["field"] == ""
        print("PASS seasonal bindings, seven rejected edits, history, paint, reopen and unbind")
    finally:
        proc.stdin.close()
        proc.wait(timeout=15)


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="season-mcp-") as root:
        game = Path(root) / "lake"
        fixture(game)
        verify(sys.argv[1], sys.argv[2], game)
