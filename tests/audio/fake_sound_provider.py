#!/usr/bin/env python3
"""Deterministic stand-in for a learned text-to-audio model (process provider protocol, SoundGenOps.cpp):
writes one WAV per variation (music: two stems) whose pitch depends on the text length, and prints the JSON reply."""
import json
import math
import pathlib
import struct
import sys


def wav(path, freq, seconds=0.3, rate=22050):
    n = int(rate * seconds)
    data = b"".join(struct.pack("<h", int(12000 * math.sin(2 * math.pi * freq * i / rate))) for i in range(n))
    hdr = b"RIFF" + struct.pack("<I", 36 + len(data)) + b"WAVEfmt " + struct.pack("<IHHIIHH", 16, 1, 1, rate, rate * 2, 2, 16)
    path.write_bytes(hdr + b"data" + struct.pack("<I", len(data)) + data)


def main():
    req = json.loads(pathlib.Path(sys.argv[1]).read_text(encoding="utf-8"))
    out = pathlib.Path(req["outDir"])
    base = 200 + 10 * len(req["text"])
    stems = []
    if req["kind"] == "music":
        for i, (name, inten) in enumerate((("pad", 0.0), ("lead", 0.5))):
            wav(out / f"{name}.wav", base * (i + 1), 2.0)
            stems.append({"name": name, "file": f"{name}.wav", "intensity": inten})
        print(json.dumps({"stems": stems, "bpm": 120, "beatsPerBar": 4, "loopSeconds": 2.0, "summary": "fake music"}))
        return 0
    for i in range(int(req.get("variations", 1))):
        wav(out / f"t{i}.wav", base + 50 * i)
        stems.append({"name": f"take{i + 1}", "file": f"t{i}.wav"})
    print("model warming up...")
    print(json.dumps({"stems": stems, "summary": "fake: " + req["text"]}))
    return 0


if __name__ == "__main__":
    sys.exit(main())
