#!/usr/bin/env python3
"""Example process provider for AIVERSE sound generation: ElevenLabs text-to-sound-effects.

Wire it in the game's audio/providers.json:
  {"providers": [{"id": "elevenlabs.sfx", "name": "ElevenLabs sound effects",
                  "command": ["python3", "<engine>/tools/audio/providers/elevenlabs_sfx.py"],
                  "kinds": ["effect", "ambient"], "timeoutSeconds": 120}]}
and set ELEVENLABS_API_KEY in the environment that starts Studio / aiversemcp. Then
  audio_generate_sound {"name": "door", "text": "old wooden door creaks open", "provider": "elevenlabs.sfx"}
bakes the takes into sounds/gen/door_N.* and audio.json. The game build never calls the network.

Protocol (apps/editor/core/SoundGenOps.cpp): argv[1] is a request JSON {kind, text, seed, duration, variations, ...,
outDir}; write audio files into outDir and print one JSON line {"stems": [{"name", "file"}], "summary"}.
This script needs network access and an API key; it is an integration example, not part of the engine's tests.
"""
import json
import os
import pathlib
import sys
import urllib.request

URL = os.environ.get("ELEVENLABS_SFX_URL", "https://api.elevenlabs.io/v1/sound-generation")


def main():
    req = json.loads(pathlib.Path(sys.argv[1]).read_text(encoding="utf-8"))
    key = os.environ.get("ELEVENLABS_API_KEY")
    if not key:
        print("ELEVENLABS_API_KEY is not set", file=sys.stderr)
        return 2
    out = pathlib.Path(req["outDir"])
    stems = []
    for i in range(max(1, int(req.get("variations", 1)))):
        body = {"text": req["text"]}
        if req.get("duration"):
            body["duration_seconds"] = min(22.0, max(0.5, float(req["duration"])))
        r = urllib.request.Request(URL, data=json.dumps(body).encode(), method="POST",
                                   headers={"xi-api-key": key, "Content-Type": "application/json", "Accept": "audio/mpeg"})
        with urllib.request.urlopen(r, timeout=110) as resp:
            data = resp.read()
        name = f"take{i + 1}.mp3"
        (out / name).write_bytes(data)
        stems.append({"name": f"take{i + 1}", "file": name})
    print(json.dumps({"stems": stems, "summary": "ElevenLabs: " + req["text"][:80]}))
    return 0


if __name__ == "__main__":
    sys.exit(main())
