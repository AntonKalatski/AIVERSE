"""mods_* operations through the standalone MCP server (aiversemcp) on a copied game: the game's mod policy (off by
default, set / refused / read back from game.json), mod scaffolding and manifests, resolution as the shipped game would
do it (sandboxed vs signed-trusted mods, permissions, JSON key conflicts, setHash), the file a game reads with mods, and
path confinement. Signs with tools/mods/aiverse_mod.py, so the engine's check of the Python tool's signature is covered.
Usage: mods_mcp.py MCP ENGINE"""
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

server, engine = sys.argv[1:3]
sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(engine) / "tools" / "mods"))
import aiverse_mod as tool  # noqa: E402

WANT = {"mods_policy_get", "mods_policy_set", "mods_resolve", "mods_preview_file", "mods_new", "mods_manifest_update"}


def call(name, **params):
    return "tools/call", {"name": name, "arguments": params}


def run(project, requests):
    requests = [("initialize", {"protocolVersion": "2024-11-05", "capabilities": {}, "clientInfo": {"name": "mods", "version": "1"}}),
                ("tools/list", {})] + requests
    lines = [json.dumps(dict(jsonrpc="2.0", id=i, method=m, params=p)) for i, (m, p) in enumerate(requests)]
    proc = subprocess.run([server, "--no-editor", "--engine", engine, "--port", "0", "--game", str(project)],
                          input="\n".join(lines) + "\n", capture_output=True, text=True, encoding="utf-8", check=True, timeout=300)
    replies = {r["id"]: r["result"] for r in map(json.loads, (l for l in proc.stdout.splitlines() if l.startswith("{"))) if "id" in r}
    tools = {t["name"] for t in replies[1]["tools"]}
    assert WANT <= tools, sorted(t for t in tools if t.startswith("mods"))
    return [replies[i] for i in range(2, len(requests))]


def payload(reply):
    assert not reply.get("isError"), reply
    return json.loads(reply["content"][0]["text"])


def error(reply):
    assert reply.get("isError"), reply
    return reply["content"][0]["text"]


def write(path, text):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text, encoding="utf-8")


templates = os.environ.get("AIVERSE_TEMPLATES_DIR") or str(Path.home() / ".aiverse/packages/templates")
with tempfile.TemporaryDirectory() as tmp:
    project = Path(tmp) / "game"
    shutil.copytree(Path(templates) / "skirmish", project)
    key = Path(tmp) / "author.key"
    public = tool.keygen(key)
    r = run(project, [
        call("mods_policy_get"),
        call("mods_policy_set", enabled=True, allow=["code"]),
        call("mods_policy_set", enabled=True, sandbox=["assets", "data"], authors=[{"name": "Studio", "keys": [public]}]),
        call("mods_policy_get"),
        call("mods_new", id="bigger-tanks", title="Bigger tanks"),
        call("mods_new", id="hud"),
        call("mods_new", id="bigger-tanks"),
        call("mods_new", id="Bad Id"),
        call("mods_new", id="x", folder="../outside"),
    ])
    first = payload(r[0])
    assert first["enabled"] is False and first["sandbox"] == ["assets", "data"] and first["protectedBuild"] is False, first
    assert "unknown permission" in error(r[1])
    chosen = payload(r[2])
    assert chosen["enabled"] and chosen["trustedAuthors"] == 1 and chosen["authorNames"] == ["Studio"], chosen
    assert payload(r[3])["enabled"] is True
    text = (project / "game.json").read_text(encoding="utf-8")
    assert '"mods"' in text and public in text, text[:600]
    assert payload(r[4])["mod"] == "mods/bigger-tanks" and payload(r[5])["ok"]
    assert "already exists" in error(r[6]) and "id:" in error(r[7]) and "escapes" in error(r[8])
    manifest = json.loads((project / "mods/bigger-tanks/mod.json").read_text(encoding="utf-8"))
    assert manifest["abi"] == "aiverse-game-mod-1" and manifest["game"]["id"] == "com.aiverse.ironandgold", manifest

    # Content: a sandboxed data mod and a UI mod (UI needs trust in this game), both patching the same rules key.
    write(project / "mods/bigger-tanks/files/models/extra.glb", "model bytes")
    write(project / "mods/bigger-tanks/patches/rules.json", '{"victory": "noUnits", "modTest": {"hp": 150}}')
    write(project / "mods/bigger-tanks/README.md", "Bigger tanks")
    write(project / "mods/hud/files/ui/mod_hud.lua", "-- ui")
    write(project / "mods/hud/patches/rules.json", '{"modTest": {"hp": 90, "armor": 2}}')
    write(project / "mods/order.json", '{"schema": 1, "order": ["hud", "bigger-tanks"]}')
    r = run(project, [
        call("mods_manifest_update", mod="mods/bigger-tanks"),
        call("mods_manifest_update", mod="mods/hud"),
        call("mods_resolve"),
        call("mods_preview_file", path="rules.json"),
        call("mods_preview_file", path="models/extra.glb"),
        call("mods_preview_file", path="../secret.json"),
        call("mods_resolve", folder="/tmp"),
    ])
    up = payload(r[0])
    assert up["permissions"] == ["assets", "data"] and up["files"] == 3 and up["changed"], up
    assert payload(r[1])["permissions"] == ["data", "ui"]
    report = payload(r[2])
    mods = {m["id"]: m for m in report["mods"]}
    assert mods["bigger-tanks"]["active"] and mods["bigger-tanks"]["trust"] == "sandboxed", mods
    assert not mods["hud"]["active"] and "only to signed mods" in mods["hud"]["error"], mods
    assert report["active"] == 1 and report["setHash"], report
    assert tmp not in json.dumps(report), "the report must not contain local paths"
    rules = payload(r[3])
    assert rules["fromMods"] and '"victory":"noUnits"' in rules["text"] and '"hp":150' in rules["text"], rules["text"][:300]
    assert payload(r[4])["fromMods"] and payload(r[4])["text"] == "model bytes"
    assert "escapes" in error(r[5]) and "project-relative" in error(r[6])

    # The author signs the UI mod with the game's trusted key: it becomes trusted, and the later mod wins the shared key.
    tool.sign(project / "mods/hud", tool.read_key(key))
    write(project / "mods/order.json", '{"schema": 1, "order": ["bigger-tanks", "hud"]}')
    r = run(project, [
        call("mods_resolve"),
        call("mods_preview_file", path="rules.json"),
        call("mods_resolve", disabled=["hud"], order=["bigger-tanks", "hud"]),
        call("mods_manifest_update", mod="mods/hud"),
    ])
    report = payload(r[0])
    mods = {m["id"]: m for m in report["mods"]}
    assert mods["hud"]["active"] and mods["hud"]["trust"] == "trusted" and mods["hud"]["signedBy"] == "Studio", mods
    assert [m["id"] for m in report["mods"] if m["active"]] == ["bigger-tanks", "hud"], report
    assert any(c["kind"] == "key" and c["target"] == "rules.json#/modTest/hp" and c["winner"] == "hud" for c in report["conflicts"]), report
    merged = payload(r[1])["text"]
    assert '"hp":90' in merged and '"armor":2' in merged and '"victory":"noUnits"' in merged, merged[:300]
    two = report["setHash"]
    one = payload(r[2])
    assert one["active"] == 1 and one["setHash"] != two, one
    assert payload(r[3])["changed"] is False   # manifest already current: the signature stays valid

    # Files no mod may ship are refused by the manifest update; a tampered signed mod is refused by resolution.
    write(project / "mods/hud/files/game.json", "{}")
    write(project / "mods/hud/files/ui/mod_hud.lua", "-- changed after signing")
    r = run(project, [call("mods_manifest_update", mod="mods/hud"), call("mods_resolve")])
    assert "may not ship files/game.json" in error(r[0])
    mods = {m["id"]: m for m in payload(r[1])["mods"]}
    assert not mods["hud"]["active"] and "SHA-256" in mods["hud"]["error"], mods
print("mods_mcp: ok")
