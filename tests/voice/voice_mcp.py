"""Voice chat over MCP (apps/editor/core/VoiceOps.cpp): voice_get / voice_set (validation, stale version, undoable write)
and voice_simulate (routing per channel, noise reduction, loss recovery, WAVs)."""
import base64
import json
from pathlib import Path
import subprocess
import sys
import tempfile


def call_all(binary, engine, project, calls):
    requests = [{"jsonrpc": "2.0", "id": 0, "method": "initialize", "params": {
        "protocolVersion": "2024-11-05", "capabilities": {}, "clientInfo": {"name": "voice-test", "version": "1"}}}]
    calls = [("open_game", {"game": str(project)})] + calls
    for index, (tool, arguments) in enumerate(calls, 1):
        requests.append({"jsonrpc": "2.0", "id": index, "method": "tools/call", "params": {"name": tool, "arguments": arguments}})
    result = subprocess.run([binary, "--engine", engine, "--no-editor", "--port", "0"],
                            input="".join(json.dumps(r) + "\n" for r in requests),
                            capture_output=True, text=True, check=True, timeout=300)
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
        (project / "game.json").write_text('{"module":"game","rules":"rules.json","maps":[{"file":"maps/map.json"}]}')
        (project / "rules.json").write_text('{"types":{"tree":{"health":{"max":100}}}}')
        (project / "maps/map.json").write_text('{"size":[16,16],"entities":[]}')
        r = call_all(binary, engine, project, [
            ("voice_get", {}),
            ("voice_set", {"voice": {"enabled": True, "mode": "open", "channel": "proximity", "microphoneReason": "Talk to your squad."}}),
            ("voice_get", {}),
            ("voice_set", {"voice": {"mode": "loud"}}),
            ("voice_set", {"voice": {"enabled": True, "volume": 3}}),
            ("voice_set", {"voice": False, "expectedVersion": "stale"}),
            ("voice_simulate", {"seconds": 5, "channel": "team"}),
            ("voice_simulate", {"seconds": 5, "channel": "all", "lossPercent": 20, "jitterMs": 60}),
            ("voice_simulate", {"seconds": 4, "channel": "proximity", "proximityRadius": 10, "includeAudio": True,
                                "peers": [{"name": "near", "team": 2, "x": 3}, {"name": "far", "team": 1, "x": 50}]}),
            ("voice_simulate", {"seconds": 4, "denoise": False}),
        ])
        g0 = ok(r[0])
        assert g0["resolved"]["enabled"] is False and "voice chat off" in g0["summary"], g0
        assert [a["action"] for a in g0["actions"]] == ["Voice.PushToTalk", "Voice.ToggleMute", "Voice.CycleChannel"]
        s1 = ok(r[1])
        assert s1["changed"] and s1["resolved"]["mode"] == "open" and s1["resolved"]["channel"] == "proximity"
        game = json.loads((project / "game.json").read_text())
        assert game["voice"]["microphoneReason"] == "Talk to your squad.", game
        g1 = ok(r[2])
        assert g1["resolved"]["enabled"] is True and g1["voice"]["mode"] == "open"
        bad(r[3], "voice.mode")
        bad(r[4], "unknown key")
        bad(r[5], "changed")
        assert json.loads((project / "game.json").read_text())["voice"]["mode"] == "open"   # refusals saved nothing

        team = ok(r[6])
        names = {l["name"]: l for l in team["listeners"]}
        print("team:", team["summary"], {k: v["framesHeard"] for k, v in names.items()})
        assert sorted(team["hearsSpeaker"]) == [2, 4], team["hearsSpeaker"]   # teammates near and far, not the enemy
        assert names["enemy, 8 m"]["framesHeard"] == 0 and names["teammate, 5 m"]["framesHeard"] > 80
        assert 4 <= team["bitrateKbps"] <= 40, team["bitrateKbps"]
        assert team["noiseReductionDb"] >= 10, team
        lossy = ok(r[7])
        print("all, 20% loss:", lossy["summary"], [(l["name"], l["framesHeard"], l["fec"], l["concealed"]) for l in lossy["listeners"]])
        assert sorted(lossy["hearsSpeaker"]) == [2, 3, 4]
        assert all(l["fec"] + l["concealed"] > 0 and l["framesHeard"] > 60 for l in lossy["listeners"])
        prox = ok(r[8])
        print("proximity 10 m:", prox["summary"])
        assert prox["hearsSpeaker"] == [2], prox["hearsSpeaker"]    # near enemy hears on proximity, far teammate does not
        for key in ("micWav_base64", "sentWav_base64", "heardWav_base64"):
            wav = base64.b64decode(prox[key])
            assert wav[:4] == b"RIFF" and len(wav) > 4 * 48000 * 2 * 0.9, (key, len(wav))
        raw = ok(r[9])
        print("no denoise:", raw["summary"])
        assert raw["noiseReductionDb"] < team["noiseReductionDb"] - 5, (raw["noiseReductionDb"], team["noiseReductionDb"])
    print("voice_mcp: all checks passed")


if __name__ == "__main__":
    main(sys.argv[1], sys.argv[2])
