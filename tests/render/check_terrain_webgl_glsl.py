#!/usr/bin/env python3
"""Compile and link every terrain GLSL variant with glslangValidator.

The sources come from the real engine headers through
aiverse_terrain_webgl_glsl --dump (same prefix as GfxGL.cpp compileStart):
GLSL ES 3.00 (WebGL2 / Android GLES3) and desktop GLSL 3.30; every ES
variant is also checked as GLSL ES 3.10 (stricter drivers on Android GLES
3.1+ parts reserve the same words). Vertex + fragment
pairs are linked together (-l) so interface mismatches fail too. This is a
compiler check, not a GPU pixel check.

usage: check_terrain_webgl_glsl.py <aiverse_terrain_webgl_glsl binary>
"""
from __future__ import annotations

import pathlib
import shutil
import subprocess
import sys
import tempfile


def main() -> int:
    if len(sys.argv) != 2:
        print(__doc__)
        return 2
    dumper = sys.argv[1]
    compiler = shutil.which("glslangValidator")
    if not compiler:
        print("FAIL: glslangValidator is required")
        return 1
    failures = 0
    with tempfile.TemporaryDirectory(prefix="terrain-glsl-") as tmp:
        out = pathlib.Path(tmp)
        subprocess.run([dumper, "--dump", str(out)], check=True)
        lines = (out / "manifest.txt").read_text().splitlines()
        jobs = []
        for line in lines:
            name, stages = line.split()
            exts = ["vert", "frag"] if stages == "vert+frag" else ["frag"]
            jobs.append((name, [out / f"{name}.{e}" for e in exts]))
            if name.startswith("es300-"):
                es31 = out / "es310"
                es31.mkdir(exist_ok=True)
                copies = []
                for e in exts:
                    text = (out / f"{name}.{e}").read_text()
                    copy = es31 / f"{name}.{e}"
                    copy.write_text(text.replace("#version 300 es\n", "#version 310 es\n", 1))
                    copies.append(copy)
                jobs.append(("es310" + name[len("es300"):], copies))
        for name, paths in jobs:
            files = [str(p) for p in paths]
            cmd = [compiler] + (["-l"] if len(files) > 1 else []) + files
            result = subprocess.run(cmd, capture_output=True, text=True, check=False)
            if result.returncode:
                failures += 1
                log = (result.stdout + result.stderr).replace(tmp, "<dump>")
                print(f"FAIL: {name}\n{log}")
        print(f"{len(jobs) - failures}/{len(jobs)} terrain GLSL programs compile and link")
    print("PASS" if failures == 0 else "FAIL")
    return 0 if failures == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
