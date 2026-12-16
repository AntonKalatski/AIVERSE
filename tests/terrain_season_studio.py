"""Exercise the Terrain inspector in a disposable Studio project through its background MCP link."""
import base64
import json
import os
from pathlib import Path
import socket
import subprocess
import sys
import tempfile
import time

from terrain_season_mcp import fixture


def verify(studio, server, capture, root):
    game = root / "FrozenLake"
    fixture(game)
    manifest = game / "game.json"
    cfg = json.loads(manifest.read_text())
    cfg["terrain"] = {"water": {"mode": "bodies", "floodMax": 1}}
    manifest.write_text(json.dumps(cfg))
    with socket.socket() as sock:
        sock.bind(("127.0.0.1", 0))
        port = str(sock.getsockname()[1])
    env = dict(os.environ, AIVERSE_BACKGROUND="1", AIVERSE_NO_FOCUS="1", CFFIXED_USER_HOME=str(root))
    host = subprocess.Popen([studio, "--background", "--listen", port, "--project", str(game)], env=env)
    client = None
    try:
        for _ in range(240):
            assert host.poll() is None, "Studio exited during launch"
            try:
                with socket.create_connection(("127.0.0.1", int(port)), timeout=1):
                    break
            except OSError:
                time.sleep(.5)
        else:
            raise TimeoutError("Studio listener")
        client = subprocess.Popen([server, "--no-editor", "--port", port, "--engine", ".", "--game", str(game)],
                                  stdin=subprocess.PIPE, stdout=subprocess.PIPE, encoding="utf-8", env=env)

        def call(name, **args):
            req = dict(jsonrpc="2.0", id=1, method="tools/call", params={"name": name, "arguments": args})
            print(json.dumps(req), file=client.stdin, flush=True)
            for line in client.stdout:
                if not line.startswith("{"):
                    continue
                reply = json.loads(line)["result"]
                if reply.get("isError"):
                    raise RuntimeError(reply["content"][0]["text"][:240])
                if name == "view_screenshot":
                    image = next(c["data"] for c in reply["content"] if c.get("type") == "image")
                    Path(capture).write_bytes(base64.b64decode(image))
                    return
                return json.loads(reply["content"][0]["text"])
            raise RuntimeError("MCP ended")

        for _ in range(60):
            try:
                call("editor_windows")
                break
            except RuntimeError as err:
                if "loading" not in str(err):
                    raise
                time.sleep(.5)
        assert sorted(call("terrain_season_get")["fields"]) == ["ice", "snow"]
        selections = {"Snow field": "snow", "Ice field": "ice", "Snow source": "physis", "Ice source": "physis"}
        request = call("editor_ui", panel="terrain", choose=[dict(label=k, value=v) for k, v in selections.items()])
        for _ in range(100):
            report = call("editor_ui_state")
            if report.get("done") and request["request"] == report["request"]:
                break
            time.sleep(.25)
        print("Studio", report.get("ok"), report.get("error"), flush=True)
        picked = {c["label"]: c["value"] for c in report.get("controls", []) if c["kind"] == "select"}
        print("selected", {k: picked.get(k) for k in selections}, flush=True)
        time.sleep(1)
        call("view_screenshot", window="all")
        assert report["ok"] and all(picked[k] == v for k, v in selections.items())
        assert "cover" not in json.loads(manifest.read_text())["terrain"]
        call("terrain_season_set", snowField="snow", iceField="ice", snowMode="physis", iceMode="physis")
        saved = json.loads(manifest.read_text())["terrain"]
        assert saved["cover"]["field"] == "snow" and saved["cover"]["ice"]["field"] == "ice"
        assert saved["water"]["floodMax"] == 1
        print("PASS Studio dropdowns, background capture and MCP save through Studio")
    finally:
        for proc in (client, host):
            if proc and proc.poll() is None:
                proc.terminate()
                try:
                    proc.wait(timeout=10)
                except subprocess.TimeoutExpired:
                    proc.kill()
                    proc.wait()


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="season-studio-") as directory:
        verify(*sys.argv[1:4], Path(directory))
