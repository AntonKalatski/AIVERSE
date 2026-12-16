#!/usr/bin/env python3
"""The game's WGSL pack stays out of the content pack.

    python3 tests/build/content_pack_wgslpack_test.py <aiversebuild>

<project>/webgpu/shaders.wgslpack (docs/webgpu.md, W7) ships next to index.html and is fetched only on
WebGPU. aiversebuild must not also put it into content.rpak, which every visitor downloads with index.data.
The test packs a tiny game with `aiversebuild --estimate --target web` and reads size-report.json: the root
webgpu/shaders.wgslpack must be missing, a file of the same name in another folder must stay. It also checks
that the loose --no-pack copy (placeContent) removes the file, as the pack leaves it out.
"""
import json, os, re, shutil, subprocess, sys, tempfile

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))


def write(path, data):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as f:
        f.write(data)


def main():
    if len(sys.argv) != 2:
        sys.exit("usage: content_pack_wgslpack_test.py <aiversebuild>")
    tool = os.path.abspath(sys.argv[1])
    failures = []
    tmp = tempfile.mkdtemp(prefix="aiverse-wgslpack-")
    try:
        game, out = os.path.join(tmp, "game"), os.path.join(tmp, "out")
        write(os.path.join(game, "game.json"), b'{"name": "Wgsl Pack Test"}\n')
        write(os.path.join(game, "data", "level.json"), b'{"size": 4}\n')
        pack = b"AIVERSE-WGSL 2\n" + b"x" * 4096
        write(os.path.join(game, "webgpu", "shaders.wgslpack"), pack)
        write(os.path.join(game, "models", "webgpu", "shaders.wgslpack"), pack)   # not the root folder: content
        r = subprocess.run([tool, "--project", game, "--engine", ROOT, "--out", out, "--target", "web", "--estimate"],
                           stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        if r.returncode != 0:
            print(r.stdout.decode("utf-8", "replace")[-2000:].replace(tmp, "$TMP").replace(ROOT, "$ROOT"))
            sys.exit(f"aiversebuild --estimate exited {r.returncode}")
        with open(os.path.join(out, "web", "size-report.json"), encoding="utf-8") as f:
            paths = {e["path"] for e in json.load(f)["files"]}
        for need in ("data/level.json", "models/webgpu/shaders.wgslpack"):
            if need not in paths:
                failures.append(f"pack lacks {need}")
        if "webgpu/shaders.wgslpack" in paths:
            failures.append("pack holds webgpu/shaders.wgslpack (shipped next to index.html already)")
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    # --no-pack: placeContent copies the folder and must drop the file as the pack does (needs a full build to run)
    with open(os.path.join(ROOT, "tools", "aiversebuild", "main.cpp"), encoding="utf-8") as f:
        m = re.search(r"void placeContent\(.*?\n\}", f.read(), re.S)
    if not m or "kWebGpuPackPath" not in m.group(0):
        failures.append("placeContent (--no-pack) does not remove webgpu/shaders.wgslpack")
    for f in failures:
        print("FAIL:", f)
    if failures:
        return 1
    print("content pack wgslpack: ok")
    return 0


if __name__ == "__main__":
    sys.exit(main())
