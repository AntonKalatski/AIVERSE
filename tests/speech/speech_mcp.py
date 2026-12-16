"""VOCE speech over MCP (apps/editor/core/SpeechOps.cpp): voices, preview (synth, inline, baked), voice_set with the
engine's checks, baked lines (speech_lines / speech_bake through tools/speech/bake_lines.py and a fake provider)."""
import base64
import os
import shutil
import json
from pathlib import Path
import subprocess
import sys
import tempfile

HERE = Path(__file__).resolve().parent


def call_all(binary, engine, project, calls):
    requests = [{"jsonrpc": "2.0", "id": 0, "method": "initialize", "params": {
        "protocolVersion": "2024-11-05", "capabilities": {}, "clientInfo": {"name": "speech-test", "version": "1"}}}]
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
    assert needle in json.dumps(payload, ensure_ascii=False), (needle, payload)


def main(binary, engine):
    with tempfile.TemporaryDirectory() as tmp:
        project = Path(tmp)
        (project / "maps").mkdir()
        (project / "audio").mkdir()
        (project / "ui").mkdir()
        (project / "game.json").write_text('{"module":"game","rules":"rules.json","maps":[{"file":"maps/map.json"}]}')
        (project / "rules.json").write_text('{"types":{"tree":{"health":{"max":100}}}}')
        (project / "maps/map.json").write_text('{"size":[16,16],"entities":[]}')
        (project / "audio.json").write_text(json.dumps({"sounds": {}}))
        (project / "audio" / "speech_lines.json").write_text(json.dumps({"narrator": ["Добро пожаловать.", "FAIL here"], "ghost": ["Ууу."]}, ensure_ascii=False), encoding="utf-8")
        (project / "ui" / "main.lua").write_text('sound.say("Стой! Кто идёт?", {voice = "narrator"})\n', encoding="utf-8")
        (project / "audio" / "speech_providers.json").write_text(json.dumps({"voices": {"narrator": {
            "command": [sys.executable, str(HERE / "fake_tts_provider.py"), "{out}"], "stdin": "{text}"}}}))
        r = call_all(binary, engine, project, [
            ("speech_voices", {}),
            ("speech_voice_set", {"name": "guard", "voice": {"preset": "male", "pitch": 95, "lang": "ru"}}),
            ("speech_voice_set", {"name": "guard2", "voice": {"pitch": 5}}),
            ("speech_voice_set", {"name": "bad", "voice": {"baked": "../outside"}}),
            ("speech_voice_set", {"name": "default", "voice": {}}),
            ("speech_preview", {"text": "Стой, кто идёт?", "voice": "guard"}),
            ("speech_preview", {"text": "Hello there", "define": {"preset": "female", "lang": "en"}, "includeAudio": False}),
            ("speech_preview", {"text": "x", "voice": "nobody"}),
            ("speech_voice_set", {"name": "narrator", "voice": {"preset": "female", "baked": "speech/narrator", "lang": "ru"}}),
            ("speech_voice_set", {"name": "ghost", "voice": {"preset": "whisper", "baked": "speech/ghost"}}),
            ("speech_lines", {}),
            ("speech_bake", {}),
            ("speech_lines", {"voice": "narrator"}),
            ("speech_preview", {"text": "Добро  пожаловать.", "voice": "narrator"}),
            ("speech_preview", {"text": "Не записано.", "voice": "narrator", "includeAudio": False}),
            ("speech_voice_set", {"name": "guard", "voice": None}),
            ("speech_voices", {}),
            ("speech_voice_set", {"name": "irina", "voice": {"neural": "voices/missing.onnx", "lang": "ru"}}),
            ("speech_preview", {"text": "Привет.", "voice": "irina", "includeAudio": False}),
        ])
        v0 = ok(r[0])
        assert [v["name"] for v in v0["voices"]] == ["default"] and len(v0["presets"]) == 7, v0
        set_guard = ok(r[1])
        assert set_guard["resolved"]["pitch"] == 95 and set_guard["resolved"]["lang"] == "ru", set_guard
        bad(r[2], "pitch")
        bad(r[3], "baked")
        bad(r[4], "default")
        pv = ok(r[5])
        assert pv["source"] == "synth" and pv["seconds"] > 0.4 and len(pv["words"]) == 3, pv["summary"]
        assert pv["words"][0]["phonemes"] and pv["visemes"][-1]["viseme"] == "silence"
        assert base64.b64decode(pv["wav_base64"])[:4] == b"RIFF"
        inline = ok(r[6])
        assert "wav_base64" not in inline and inline["words"][0]["lang"] == "en" and inline["voice"] == ""
        bad(r[7], "unknown voice")
        ok(r[8]); ok(r[9])
        lines = ok(r[10])
        st = {(l["voice"], l["text"]): l["status"] for l in lines["lines"]}
        assert st == {("narrator", "Добро пожаловать."): "pending", ("narrator", "FAIL here"): "pending",
                      ("narrator", "Стой! Кто идёт?"): "pending", ("ghost", "Ууу."): "no-provider"}, st
        baked = ok(r[11])
        assert baked["baked"] == 2 and baked["failed"] == 2, baked
        failed = [l for l in baked["lines"] if l["status"] == "failed"]
        assert len(failed) == 1 and "refused" in failed[0]["error"], failed
        again = ok(r[12])
        st = {l["text"]: l["status"] for l in again["lines"]}
        assert st["Добро пожаловать."] == "kept" and st["Стой! Кто идёт?"] == "kept" and st["FAIL here"] == "pending", st
        assert all(l["voice"] == "narrator" for l in again["lines"])
        hit = ok(r[13])
        assert hit["source"] == "baked" and abs(hit["seconds"] - (0.4 + 0.06 * len("Добро пожаловать."))) < 0.05, hit["summary"]
        assert hit["words"][0]["start"] > 0.15 and hit["words"][-1]["end"] < hit["seconds"] - 0.15, hit["words"]
        miss = ok(r[14])
        assert miss["source"] == "synth" and any("no baked line" in w for w in miss["warnings"]), miss
        ok(r[15])
        v1 = ok(r[16])
        assert sorted(v["name"] for v in v1["voices"]) == ["default", "ghost", "narrator"], v1["voices"]
        files = sorted(p.name for p in (project / "speech" / "narrator").iterdir())
        assert len(files) == 3 and "index.json" in files, files
        assert ok(r[17])["resolved"]["neural"] == "voices/missing.onnx"
        fallback = ok(r[18])
        assert fallback["source"] == "synth" and any("cannot read voices/missing.onnx" in w for w in fallback["warnings"]), fallback
        # A real Piper voice (not in the repository): AIVERSE_PIPER_MODEL=<voice>.onnx with <voice>.onnx.json beside it.
        model = os.environ.get("AIVERSE_PIPER_MODEL")
        if model:
            (project / "voices").mkdir()
            shutil.copy(model, project / "voices" / "v.onnx")
            shutil.copy(model + ".json", project / "voices" / "v.onnx.json")
            n = call_all(binary, engine, project, [
                ("speech_voice_set", {"name": "nv", "voice": {"neural": "voices/v.onnx", "lang": "ru"}}),
                ("speech_preview", {"text": "Здравствуй, путник.", "voice": "nv"}),
            ])
            ok(n[0])
            pv = ok(n[1])
            assert pv["source"] == "neural" and pv["sampleRate"] == 22050 and pv["ipa"] == "zdrˈɑstvuj, pˈutnʲik.", pv["summary"]
            assert len(pv["words"]) == 2 and pv["words"][1]["start"] > pv["words"][0]["end"], pv["words"]
            print("speech MCP: neural voice", pv["summary"])
    print("speech MCP: ok")


if __name__ == "__main__":
    main(sys.argv[1], sys.argv[2])
