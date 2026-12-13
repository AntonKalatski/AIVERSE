#!/usr/bin/env python3
"""Symbolize device telemetry stack frames with your own unstripped build (docs/device-telemetry.md).

Crash reports carry frames as "module+0xoffset [symbol]" (file names only, never folders). Point this script at the
folder with the unstripped binaries of the same build (the .so / executable / .dylib with symbols, or a .dSYM bundle's
DWARF file) and it prints function, file and line for every frame it can resolve, using llvm-symbolizer, addr2line or
atos, whichever is installed.

    python3 tools/telemetry/symbolize.py --symbols <folder> --server http://127.0.0.1:8791 --signature 380c46fe185a03ca
    python3 tools/telemetry/symbolize.py --symbols <folder> "libgame.so+0x1a2b3c" "libgame.so+0x1a2000"
"""
import argparse
import json
import shutil
import subprocess
import sys
import urllib.request
from pathlib import Path


def find_binary(folder: Path, module: str):
    for cand in (folder / module, *folder.rglob(module)):
        if cand.is_file():
            return cand
    return None


def resolve(binary: Path, offset: int) -> str:
    if shutil.which("llvm-symbolizer"):
        out = subprocess.run(["llvm-symbolizer", "--obj", str(binary), "--relative-address", hex(offset)],
                             capture_output=True, text=True).stdout.strip().splitlines()
        if out:
            return " ".join(out[:2])
    if shutil.which("addr2line"):
        out = subprocess.run(["addr2line", "-f", "-C", "-e", str(binary), hex(offset)], capture_output=True, text=True).stdout
        return " ".join(out.split())
    if shutil.which("atos"):
        return subprocess.run(["atos", "-o", str(binary), "-l", "0x0", hex(offset)], capture_output=True, text=True).stdout.strip()
    return "(no symbolizer installed: llvm-symbolizer, addr2line or atos)"


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--symbols", required=True, type=Path, help="folder with the unstripped binaries of the build")
    ap.add_argument("--server", default="", help="telemetry server base URL (with --signature)")
    ap.add_argument("--signature", default="", help="crash group to fetch from the server")
    ap.add_argument("--token", default="", help="read token of the server")
    ap.add_argument("frames", nargs="*")
    args = ap.parse_args(argv)
    frames = list(args.frames)
    if args.signature:
        req = urllib.request.Request(f"{args.server.rstrip('/')}/v1/crash/{args.signature}",
                                     headers={"Authorization": f"Bearer {args.token}"} if args.token else {})
        with urllib.request.urlopen(req) as r:
            frames += json.loads(r.read())["frames"]
    for i, frame in enumerate(frames):
        head = frame.split(" ", 1)[0]
        module, _, off = head.rpartition("+")
        try:
            offset = int(off, 16)
        except ValueError:
            print(f"#{i:<2} {frame}")
            continue
        binary = find_binary(args.symbols, module) if module and module != "?" else None
        print(f"#{i:<2} {frame}\n     {resolve(binary, offset) if binary else '(binary not found in --symbols)'}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
