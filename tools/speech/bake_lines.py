#!/usr/bin/env python3
"""Bake speech lines with an external voice for VOCE "baked" voices (docs/speech.md "External and neural voices").

  python3 tools/speech/bake_lines.py <game folder> [--voice NAME] [--force] [--dry-run]

Reads <game>/audio.json "speech" voices that have "baked": "<folder>", the lines to bake from
<game>/audio/speech_lines.json ({"<voice>": ["line", ...]}) plus every literal sound.say("...", {voice = "<voice>"})
in the game's Lua, and the providers from <game>/audio/speech_providers.json:

  {"voices": {"irina": {"command": ["piper", "-m", "voices/ru-irinia-medium.onnx", "-f", "{out}"], "stdin": "{text}"}}}

Each line becomes <game>/<baked>/<key>.wav where key = FNV-1a 64 (hex) of the normalized text, the same key the
engine computes (engine/audio/SpeechPlayer.h bakedLineKey). The provider gets the text without VOCE markup
("+" stress marks, *emphasis*, [pause 300]). "{out}" and "{text}" are replaced in the command and in "stdin"; no
shell is used; "{markup}" passes the line with its VOCE markup instead (for aiverse_speech_say, which renders the
on-device neural voice). Existing files are kept unless --force. Writes <baked>/index.json (key -> text) for review.
Editor-time only: the game build never calls a provider. Providers may need models or API keys of their own.
"""
import argparse
import json
import pathlib
import re
import subprocess
import sys


def normalize(text):
    # same rule as audio::bakedLineKey: only space, tab, CR, LF count as whitespace
    return " ".join(w for w in re.split(r"[ \t\r\n]+", text) if w)


def line_key(text):
    h = 1469598103934665603
    for b in normalize(text).encode("utf-8"):
        h ^= b
        h = (h * 1099511628211) & 0xFFFFFFFFFFFFFFFF
    return f"{h:016x}"


def plain(text):
    text = re.sub(r"\[[a-z]+(\s+[0-9.]+)?\]", " ", text)
    text = text.replace("+", "").replace("*", "")
    return normalize(text)


def read_json(path, default):
    if not path.exists():
        return default
    raw = path.read_text(encoding="utf-8")
    raw = "\n".join(l for l in raw.split("\n") if not l.lstrip().startswith("//"))
    return json.loads(raw)


SAY = re.compile(r"""sound\.say\(\s*(?P<q>["'])(?P<text>(?:\\.|(?!(?P=q)).)*)(?P=q)\s*,\s*\{[^}]*voice\s*=\s*["'](?P<voice>[^"']+)["']""")


def scan_lua(game):
    found = {}
    for f in sorted(game.rglob("*.lua")):
        for m in SAY.finditer(f.read_text(encoding="utf-8", errors="replace")):
            text = m.group("text").encode().decode("unicode_escape").encode("latin-1").decode("utf-8")
            found.setdefault(m.group("voice"), []).append(text)
    return found


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("game")
    ap.add_argument("--voice")
    ap.add_argument("--force", action="store_true")
    ap.add_argument("--dry-run", action="store_true")
    ap.add_argument("--json", action="store_true", help="print one JSON report (Studio / MCP speech_lines, speech_bake)")
    a = ap.parse_args()
    if a.json:
        # The native MCP host reads UTF-8 bytes even on legacy Windows code pages.
        sys.stdout.reconfigure(encoding="utf-8")
    game = pathlib.Path(a.game).resolve()   # providers run in the game folder: {out} must not be relative to ours
    bank = read_json(game / "audio.json", {})
    voices = {n: v for n, v in bank.get("speech", {}).get("voices", {}).items() if v.get("baked")}
    providers = read_json(game / "audio" / "speech_providers.json", {}).get("voices", {})
    lines = read_json(game / "audio" / "speech_lines.json", {})
    for v, ls in scan_lua(game).items():
        lines.setdefault(v, []).extend(ls)
    report = []
    made = kept = failed = 0

    def log(msg):
        print(msg, file=sys.stderr if a.json else sys.stdout)

    for name, voice in sorted(voices.items()):
        if a.voice and name != a.voice:
            continue
        todo = list(dict.fromkeys(normalize(t) for t in lines.get(name, []) if normalize(t)))
        prov = providers.get(name)
        out_dir = game / voice["baked"]
        index = read_json(out_dir / "index.json", {})
        for text in todo:
            key = line_key(text)
            out = out_dir / f"{key}.wav"
            row = {"voice": name, "key": key, "text": text, "file": f"{voice['baked']}/{key}.wav"}
            report.append(row)
            index[key] = text
            if out.exists() and not a.force:
                row["status"] = "kept"
                kept += 1
                continue
            if not prov:
                row["status"] = "no-provider"
                failed += 1
                continue
            say = plain(text)
            if a.dry_run:
                row["status"] = "pending"
                log(f"{name}: {key} <- {say!r}")
                continue
            out_dir.mkdir(parents=True, exist_ok=True)
            # {markup}: the line as written ("+" stress, *emphasis*, [pause]) for providers that read VOCE markup
            # (aiverse_speech_say); {text}: plain text for other engines.
            cmd = [c.replace("{out}", str(out)).replace("{markup}", text).replace("{text}", say) for c in prov["command"]]
            stdin = prov.get("stdin")
            if stdin:
                stdin = stdin.replace("{markup}", text)
            try:
                r = subprocess.run(cmd, input=(stdin.replace("{text}", say) if stdin else None), text=True,
                                   encoding="utf-8", errors="replace", capture_output=True, cwd=game, timeout=prov.get("timeoutSeconds", 120))
                code, err = r.returncode, r.stderr
            except (OSError, subprocess.TimeoutExpired) as e:
                code, err = -1, str(e)
            if code != 0 or not out.exists():
                row["status"] = "failed"
                row["error"] = f"provider failed ({code}): {err.strip()[-300:]}"
                log(f"{name}: {say!r}: {row['error']}")
                failed += 1
                continue
            row["status"] = "baked"
            made += 1
        if not prov and todo:
            log(f"voice '{name}': no provider in audio/speech_providers.json ({len(todo)} lines)")
        if not a.dry_run and out_dir.exists():
            (out_dir / "index.json").write_text(json.dumps(index, ensure_ascii=False, indent=1, sort_keys=True) + "\n", encoding="utf-8")
    if a.json:
        print(json.dumps({"lines": report, "baked": made, "kept": kept, "failed": failed, "dryRun": a.dry_run,
                          "voices": sorted(voices), "providers": sorted(providers)}, ensure_ascii=False))
    else:
        print(f"baked {made}, kept {kept}, failed {failed}")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
