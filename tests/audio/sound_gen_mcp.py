"""Sound generation over MCP (apps/editor/core/SoundGenOps.cpp): providers, preview, sound / music in describe, synth
and bake modes, a process provider (fake model), refusals, and the MARKUP LivePatch payload."""
import base64
import json
from pathlib import Path
import struct
import subprocess
import sys
import tempfile

HERE = Path(__file__).resolve().parent


def call_all(binary, engine, project, calls):
    requests = [{"jsonrpc": "2.0", "id": 0, "method": "initialize", "params": {
        "protocolVersion": "2024-11-05", "capabilities": {}, "clientInfo": {"name": "sound-gen-test", "version": "1"}}}]
    calls = [("open_game", {"game": str(project)})] + calls
    for index, (tool, arguments) in enumerate(calls, 1):
        requests.append({"jsonrpc": "2.0", "id": index, "method": "tools/call", "params": {"name": tool, "arguments": arguments}})
    result = subprocess.run([binary, "--engine", engine, "--no-editor", "--port", "0"],
                            input="".join(json.dumps(r) + "\n" for r in requests),
                            capture_output=True, text=True, encoding="utf-8", errors="replace", check=True, timeout=300)
    replies = {r["id"]: r for line in result.stdout.splitlines() if line.startswith("{")
               for r in [json.loads(line)] if "id" in r}
    out = []
    for i, (tool, _) in enumerate(calls, 1):
        reply = replies[i]["result"]
        payload = json.loads(reply["content"][0]["text"])
        out.append((tool, bool(reply.get("isError")) or "error" in payload, payload))
    return out[1:]


def ok(entry):
    tool, err, payload = entry
    assert not err, (tool, payload)
    return payload


def bad(entry, needle=""):
    tool, err, payload = entry
    assert err, (tool, payload)
    assert needle in json.dumps(payload), (needle, payload)


def main(binary, engine):
    with tempfile.TemporaryDirectory() as tmp:
        project = Path(tmp)
        (project / "maps").mkdir()
        (project / "audio").mkdir()
        (project / "game.json").write_text('{"module":"game","rules":"rules.json","maps":[{"file":"maps/map.json"}]}')
        (project / "rules.json").write_text('{"types":{"tree":{"health":{"max":100}}}}')
        (project / "maps/map.json").write_text('{"size":[16,16],"entities":[]}')
        (project / "audio.json").write_text(json.dumps({"sounds": {"boom": {"files": ["missing.ogg"], "volume": 0.7}}}, indent=2))
        (project / "audio" / "providers.json").write_text(json.dumps({"providers": [
            {"id": "fake.model", "name": "Fake model", "command": [sys.executable, str(HERE / "fake_sound_provider.py")],
             "kinds": ["effect", "music"], "timeoutSeconds": 60}]}))
        r = call_all(binary, engine, project, [
            ("audio_generate_providers", {}),
            ("audio_generate_preview", {"text": "тяжёлый взрыв вдалеке", "variations": 2}),
            ("audio_generate_preview", {"kind": "music", "text": "epic battle 150 bpm", "bars": 4}),
            ("audio_generate_sound", {"name": "boom", "text": "heavy explosion"}),
            ("audio_generate_sound", {"name": "coin", "text": "retro coin", "mode": "synth", "bus": "ui"}),
            ("audio_generate_sound", {"name": "door", "text": "door", "provider": "fake.model", "variations": 2}),
            ("audio_generate_music", {"name": "battle", "text": "tense battle", "bars": 4}),
            ("audio_generate_music", {"name": "menu", "text": "calm menu", "bars": 2, "mode": "bake"}),
            ("audio_generate_music", {"name": "fake", "text": "anything", "provider": "fake.model"}),
            ("audio_generate_livepatch", {"target": "sound", "name": "boom", "text": "smaller explosion", "preview": True}),
            ("audio_generate_livepatch", {"target": "music", "name": "battle", "text": "calmer battle", "bars": 4}),
            ("audio_generate_sound", {"name": "x", "text": "boom", "provider": "fake.model", "mode": "describe"}),
            ("audio_generate_sound", {"name": "../x", "text": "boom"}),
            ("audio_generate_preview", {"text": "boom", "provider": "nope"}),
            ("audio_generate_livepatch", {"target": "music", "name": "battle", "synth": {"wave": "sine"}}),
        ])
        prov = ok(r[0])
        ids = {p["id"] for p in prov["providers"]}
        assert {"sfx.procedural", "music.procedural", "fake.model"} <= ids, ids
        assert "explosion" in prov["archetypes"] and "battle" in prov["moods"], prov
        pv = ok(r[1])
        assert pv["provider"] == "sfx.procedural" and len(pv["stems"]) == 2 and pv["stems"][0]["wav_base64"], pv["summary"]
        assert "взрыв" in pv["matched"] and pv["synth"], pv
        assert base64.b64decode(pv["stems"][0]["wav_base64"])[:4] == b"RIFF"
        mv = ok(r[2])
        assert [s["name"] for s in mv["stems"]] == ["pad", "bass", "melody", "drums"] and round(mv["bpm"]) == 150, mv["summary"]
        assert "wav_base64" not in mv["stems"][0], "music audio only on request"
        ok(r[3]); ok(r[4])
        door = ok(r[5])
        assert door["mode"] == "bake" and door["files"] == ["sounds/gen/door_1.wav", "sounds/gen/door_2.wav"], door
        ok(r[6])
        menu = ok(r[7])
        assert len(menu["entry"]["layers"]) == 4 and menu["entry"]["bpm"] > 0, menu
        fake = ok(r[8])
        assert len(fake["entry"]["layers"]) == 2, fake
        lp = ok(r[9])
        raw = base64.b64decode(lp["payload_base64"])
        assert lp["target"] == "sound-gen:boom" and raw[:8] == b"LPSGEN1\n"
        n = struct.unpack("<I", raw[8:12])[0]
        hdr = json.loads(raw[12:12 + n])
        assert hdr["generate"]["text"] == "smaller explosion" and hdr["preview"] is True, hdr
        assert ok(r[10])["target"] == "music-gen:battle"
        bad(r[11], "bake")
        bad(r[12], "name")
        bad(r[13], "unknown sound provider")
        bad(r[14], "synth")

        bank = json.loads((project / "audio.json").read_text(encoding="utf-8"))
        assert bank["sounds"]["boom"]["generate"]["text"] == "heavy explosion" and bank["sounds"]["boom"]["volume"] == 0.7, bank
        assert "files" not in bank["sounds"]["boom"], "old source dropped"
        assert isinstance(bank["sounds"]["coin"]["synth"], list) and bank["sounds"]["coin"]["bus"] == "ui"
        assert bank["music"]["battle"]["generate"]["bars"] == 4
        for f in door["files"] + [l["file"] for l in menu["entry"]["layers"]]:
            assert (project / f).read_bytes()[:4] == b"RIFF", f
    print("Sound generation MCP PASS")


if __name__ == "__main__":
    main(sys.argv[1], sys.argv[2])
