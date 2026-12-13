#!/usr/bin/env python3
"""Stage an Emscripten web build for a static host (GitHub Pages, any plain HTTPS file server).

  python3 tools/web/stage_static.py <build dir with index.html/js/wasm/data> <output dir> [--part-size 8]

- index.data is split into content-addressed parts (default 8 MiB; GitHub rejects files over 100 MB and
  warns over 50 MB) listed with sizes and SHA-256 integrity in startup.json; unchanged parts stay cached.
- start.js loads the parts in parallel and hands them to the runtime; isolation.js is a service worker that
  adds the COOP/COEP headers threads need when the host cannot send them (one guarded reload).
- _headers (Netlify / Cloudflare Pages) sends real COOP/COEP where supported; .nojekyll keeps GitHub Pages
  from dropping files.
Stdlib only. Prints a JSON summary.
"""
import argparse
import base64
import hashlib
import json
import re
import shutil
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
STATIC = ROOT / "platform" / "web" / "static"


def split_data(data_file, target, part_bytes):
    """Write content-addressed parts of data_file under target/startup and return the manifest."""
    pieces = target / "startup"
    pieces.mkdir(parents=True, exist_ok=True)
    parts, offset = [], 0
    with data_file.open("rb") as stream:
        while chunk := stream.read(part_bytes):
            digest = hashlib.sha256(chunk)
            path = pieces / (digest.hexdigest() + ".bin")
            path.write_bytes(chunk)
            parts.append(dict(path="startup/" + path.name, offset=offset, length=len(chunk),
                              integrity="sha256-" + base64.b64encode(digest.digest()).decode()))
            offset += len(chunk)
    return dict(size=offset, parts=parts)


def stage(player, output, part_mib=8):
    for name in ("index.html", "index.js", "index.wasm", "index.data"):
        if not (player / name).is_file():
            raise SystemExit(f"missing {name} in the build directory (build the web target first)")
    output.mkdir(parents=True, exist_ok=True)
    for name in ("index.js", "index.wasm"):
        shutil.copy2(player / name, output / name)
    for extra in ("THIRD_PARTY_NOTICES.txt", "shaders.wgslpack"):   # WebGPU pack: fetched only on WebGPU
        if (player / extra).is_file():
            shutil.copy2(player / extra, output / extra)
    for path in STATIC.iterdir():
        shutil.copy2(path, output / path.name)
    html, count = re.subn(r'(<script\b[^>]*\bsrc=)(["\']?)index\.js\2', r'\1"start.js"', (player / "index.html").read_text())
    if count != 1:
        raise SystemExit("index.html: expected exactly one <script src=index.js> entry")
    (output / "index.html").write_text(html)
    old = output / "startup"
    if old.is_dir():
        shutil.rmtree(old)
    manifest = split_data(player / "index.data", output, part_mib * 1024 * 1024)
    (output / "startup.json").write_text(json.dumps(manifest))
    (output / "_headers").write_text("/*\n  Cross-Origin-Opener-Policy: same-origin\n  Cross-Origin-Embedder-Policy: require-corp\n")
    (output / ".nojekyll").write_text("")
    return dict(output=str(output), dataBytes=manifest["size"], parts=len(manifest["parts"]),
                largestPart=max((p["length"] for p in manifest["parts"]), default=0))


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("build", type=Path)
    p.add_argument("output", type=Path)
    p.add_argument("--part-size", type=int, default=8, help="part size in MiB (1..48)")
    a = p.parse_args()
    if not 1 <= a.part_size <= 48:
        raise SystemExit("--part-size must be 1..48 MiB")
    print(json.dumps(stage(a.build.resolve(), a.output.resolve(), a.part_size)))


if __name__ == "__main__":
    sys.exit(main())
