#!/usr/bin/env python3
"""pack_sound_gen.py: LPSGEN1 framing, targets, refusals and the audio.json carry-over bundle."""
import base64
import json
import pathlib
import struct
import subprocess
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[2]
TOOL = ROOT / "tools" / "agent_bridge" / "pack_sound_gen.py"


def run(*args):
    r = subprocess.run([sys.executable, str(TOOL), *args], capture_output=True, text=True)
    return r.returncode, r.stdout, r.stderr


def header(payload_b64):
    raw = base64.b64decode(payload_b64)
    assert raw[:8] == b"LPSGEN1\n", raw[:8]
    n = struct.unpack("<I", raw[8:12])[0]
    assert len(raw) == 12 + n, "JSON only, no body"
    return json.loads(raw[12:12 + n])


def main():
    code, out, err = run("sound", "boom", "heavier distant explosion", "--variations", "3", "--preview")
    assert code == 0, err
    j = json.loads(out)
    assert j["kind"] == "Sound" and j["target"] == "sound-gen:boom"
    h = header(j["payload_base64"])
    assert h == {"generate": {"text": "heavier distant explosion", "variations": 3}, "preview": True}, h

    code, out, err = run("sound", "blip", "--synth", '[{"wave":"square","freq":[880,220],"duration":0.15}]')
    assert code == 0, err
    assert header(json.loads(out)["payload_base64"])["synth"][0]["wave"] == "square"

    code, out, err = run("music", "battle", "tense battle", "--bars", "8", "--bpm", "150")
    assert code == 0, err
    j = json.loads(out)
    assert j["target"] == "music-gen:battle"
    assert header(j["payload_base64"]) == {"generate": {"text": "tense battle", "bpm": 150.0, "bars": 8}}

    assert run("sound", "boom")[0] == 2, "description required"
    assert run("sound", "../x", "boom")[0] == 2, "bad name"
    assert run("music", "m", "x", "--synth", "[]")[0] == 2, "synth only for sounds"
    assert run("sound", "boom", "x" * 1100)[0] == 2, "long description"

    with tempfile.TemporaryDirectory() as d:
        proj = pathlib.Path(d)
        (proj / "audio.json").write_text(json.dumps({"sounds": {"boom": {"files": ["a.ogg"], "volume": 0.8}},
                                                     "music": {"battle": {"layers": ["x.ogg"], "bpm": 120}}}, indent=2))
        code, out, err = run("sound", "boom", "heavier explosion", "--project", str(proj))
        assert code == 0, err
        b = json.loads(out)["bundle"]
        assert b["files"][0]["path"] == "audio.json"
        diff = base64.b64decode(b["diff_base64"]).decode()
        assert '"generate": "heavier explosion"' in diff and '-        "a.ogg"' in diff, diff
        assert '"volume": 0.8' in diff or "volume" not in diff.split("+++")[1].split("\n-")[0]
        code, out, err = run("music", "battle", "calm", "--project", str(proj))
        assert code == 0, err
        diff = base64.b64decode(json.loads(out)["bundle"]["diff_base64"]).decode()
        assert '"generate": "calm"' in diff and '-        "x.ogg"' in diff, diff
        assert run("sound", "nope", "x", "--project", str(proj))[0] == 2, "unknown entry refused"
    print("pack_sound_gen: PASS")


if __name__ == "__main__":
    main()
