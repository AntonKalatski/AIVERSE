#!/usr/bin/env python3
"""Build a LivePatch sound-gen / music-gen payload (engine/livepatch/SoundGenPatch.h) for livepatch_propose, and the
matching carry-over bundle that writes the same value into the project's audio.json.

  pack_sound_gen.py sound boom "heavier distant explosion" [--variations 3] [--seed 7] [--preview]
  pack_sound_gen.py sound blip --synth '[{"wave":"square","freq":[880,220],"duration":0.15}]'
  pack_sound_gen.py music battle "tense battle, 150 bpm" [--bars 8] [--bpm 150] [--key D] [--scale minor]

The packet is JSON only (LPSGEN1 framing): the device renders it with the built-in deterministic providers while
the game stays paused in MARKUP. Prints {"kind":"Sound","target":"sound-gen:NAME","payload_base64":...}; --out FILE
writes the raw packet instead. With --project DIR also prints "bundle" (or writes --bundle FILE): a project patch for
livepatch_record_project_patch / carry_over.py that sets sounds.NAME.generate (or music.NAME.generate) in
DIR/audio.json and drops the entry's previous file / files / synth / generate source.
"""
import argparse
import base64
import json
import pathlib
import re
import struct
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))

MAGIC = b"LPSGEN1\n"
NAME = re.compile(r"[A-Za-z0-9_.:\-]{1,128}")
SOURCES = ("file", "files", "synth", "generate")


class PackError(ValueError):
    pass


def frame(header):
    h = json.dumps(header, separators=(",", ":"), ensure_ascii=False).encode()
    if len(h) > 4096:
        raise PackError("header too large (4096 bytes)")
    return MAGIC + struct.pack("<I", len(h)) + h


def generate_value(text, a):
    v = {"text": text}
    for key in ("seed", "variations", "duration", "bpm", "bars", "key", "scale"):
        val = getattr(a, key, None)
        if val not in (None, "", 0):
            v[key] = val
    if getattr(a, "kind_ambient", False):
        v["kind"] = "ambient"
    return v if len(v) > 1 else text


def header_for(kind, a):
    if kind == "sound" and a.synth:
        synth = json.loads(a.synth)
        if not isinstance(synth, (dict, list)):
            raise PackError("--synth must be a JSON object or array")
        h = {"synth": synth}
    else:
        if not a.text:
            raise PackError("a description is required (or --synth for sounds)")
        if len(a.text.encode()) > 1024:
            raise PackError("description longer than 1024 bytes")
        h = {"generate": generate_value(a.text, a)}
    if kind == "sound" and a.preview:
        h["preview"] = True
    return h


def project_change(project, kind, name, header):
    """(relpath, old_text, new_text) setting the entry's source in audio.json."""
    path = pathlib.Path(project) / "audio.json"
    if not path.is_file():
        raise PackError("project has no audio.json")
    old = path.read_text(encoding="utf-8")
    bank = json.loads(old)
    section = "sounds" if kind == "sound" else "music"
    entries = bank.setdefault(section, {})
    if name not in entries:
        raise PackError(f"audio.json has no {section}.{name}")
    entry = entries[name]
    if not isinstance(entry, dict):
        entry = {}
    for k in SOURCES + (("layers",) if kind == "music" else ()):
        entry.pop(k, None)
    if "synth" in header:
        entry["synth"] = header["synth"]
    else:
        entry["generate"] = header["generate"]
    entries[name] = entry
    return "audio.json", old, json.dumps(bank, indent=2, ensure_ascii=False) + "\n"


def main(argv=None):
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("kind", choices=["sound", "music"])
    p.add_argument("name")
    p.add_argument("text", nargs="?", default="")
    p.add_argument("--synth", help="sounds: explicit synth layers (JSON) instead of a description")
    p.add_argument("--seed", type=int)
    p.add_argument("--variations", type=int)
    p.add_argument("--duration", type=float)
    p.add_argument("--ambient", dest="kind_ambient", action="store_true", help="sounds: render as a loopable bed")
    p.add_argument("--bpm", type=float)
    p.add_argument("--bars", type=int)
    p.add_argument("--key")
    p.add_argument("--scale")
    p.add_argument("--preview", action="store_true", help="sounds: play once on the device right after publishing")
    p.add_argument("--project", help="project folder: also build the audio.json carry-over bundle")
    p.add_argument("--bundle", help="write the carry-over bundle to this file")
    p.add_argument("--out", help="write the raw packet here instead of printing JSON")
    a = p.parse_args(argv)
    try:
        if not NAME.fullmatch(a.name) or ".." in a.name:
            raise PackError("name: letters, digits and _ . : - (<= 128)")
        if a.kind == "music" and a.synth:
            raise PackError("--synth is for sounds")
        header = header_for(a.kind, a)
        raw = frame(header)
        target = ("sound-gen:" if a.kind == "sound" else "music-gen:") + a.name
        out = {"kind": "Sound", "target": target}
        if a.project:
            from native_module import bundle
            b = bundle([project_change(a.project, a.kind, a.name, header)])
            if a.bundle:
                pathlib.Path(a.bundle).write_text(json.dumps(b, indent=2) + "\n", encoding="utf-8")
            else:
                out["bundle"] = b
        if a.out:
            pathlib.Path(a.out).write_bytes(raw)
            if a.bundle or not a.project:
                print(json.dumps(out))
            return 0
        out["payload_base64"] = base64.b64encode(raw).decode()
        print(json.dumps(out))
        return 0
    except (PackError, json.JSONDecodeError, OSError) as e:
        print(f"pack_sound_gen: {e}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    sys.exit(main())
