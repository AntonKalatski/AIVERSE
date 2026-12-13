#!/usr/bin/env python3
"""A game's exported sources must configure on their own.

    python3 tests/build/export_configure_test.py [--project DIR] [--keep]

aiversebuild (tools/aiversebuild/main.cpp, exportSources) copies only part of the engine tree into a
game's build: the directories listed there plus CMakeLists.txt and LICENSE. The root CMakeLists.txt is
the same file the engine builds with, so every target it adds unconditionally must have its sources in
that set; a tool or test under tools/, tests/ or games/ breaks every game export (Xcode project for iOS,
desktop, web, Android). This test reads the exported set from exportSources itself, recreates it with
symlinks in a temp folder and runs a CMake configure with the options aiversebuild passes (cmakeVars).
It fails on any configure error, naming the missing file CMake reports.
"""
import argparse, os, re, shutil, subprocess, sys, tempfile

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
MAIN = os.path.join(ROOT, "tools", "aiversebuild", "main.cpp")


def exported_paths():
    """Repository-relative paths exportSources copies, read from its source so the test follows it."""
    text = open(MAIN, encoding="utf-8").read()
    m = re.search(r"void exportSources\(const Options& o, const fs::path& dst\) \{(.*?)\n\}", text, re.S)
    if not m:
        sys.exit("exportSources not found in tools/aiversebuild/main.cpp")
    body = m.group(1)
    paths = []
    loop = re.search(r"for \(const char\* d : \{([^}]*)\}\)", body)
    if loop:
        paths += re.findall(r'"([^"]+)"', loop.group(1))
    for chain in re.findall(r"copy(?:Dir|File)\(o\.engine((?:\s*/\s*\"[^\"]+\")+)", body):
        paths.append("/".join(re.findall(r'"([^"]+)"', chain)))
    paths = sorted(set(paths))
    for need in ("engine", "CMakeLists.txt"):
        if need not in paths:
            sys.exit(f"exportSources no longer copies {need}? parsed: {paths}")
    return paths


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--project", default=os.path.join(ROOT, "demos", "order-upgrade"),
                    help="game folder used as the content directory")
    ap.add_argument("--keep", action="store_true", help="keep the temp folder")
    a = ap.parse_args()
    if not shutil.which("cmake"):
        print("SKIP: cmake not found")
        return 77
    paths = exported_paths()
    tmp = tempfile.mkdtemp(prefix="aiverse-export-")
    try:
        src = os.path.join(tmp, "src")
        for rel in paths:
            origin = os.path.join(ROOT, rel)
            if not os.path.exists(origin):
                continue   # optional parts (tools/metal) may be absent
            dst = os.path.join(src, rel)
            os.makedirs(os.path.dirname(dst), exist_ok=True)
            if os.path.isdir(origin):
                os.symlink(origin, dst, target_is_directory=True)
            else:
                shutil.copy2(origin, dst)
        with open(os.path.join(src, "project-notices.txt"), "w") as f:
            f.write("Export check: no project notices.\n")
        generator = ["-G", "Ninja"] if shutil.which("ninja") else []
        cmd = ["cmake", "-S", src, "-B", os.path.join(tmp, "build"), *generator,
               "-DCMAKE_BUILD_TYPE=Release", f"-DAIVERSE_CONTENT_DIR={a.project}",
               f"-DAIVERSE_PROJECT_NOTICES={os.path.join(src, 'project-notices.txt')}", "-DAIVERSE_NATIVE_DIR=",
               "-DAIVERSE_GAME_NAME=Export Check", "-DAIVERSE_GAME_ID=com.aiverse.exportcheck",
               "-DAIVERSE_GAME_VERSION=1.0.0", "-DAIVERSE_GAME_BUILD=1", "-DAIVERSE_GAME_EXECUTABLE=ExportCheck",
               "-DAIVERSE_BUILD_EDITOR=OFF", "-DAIVERSE_BUILD_STUDIO_HTML5=OFF", "-DAIVERSE_BUILD_TOOLS=OFF",
               "-DAIVERSE_BUILD_TESTS=OFF", "-DAIVERSE_BUILD_HEADLESS=OFF", "-DAIVERSE_BUILD_SERVER=OFF",
               "-DAIVERSE_BUILD_FPS_CLIENT=OFF", "-DAIVERSE_FETCH_TEMPLATES=OFF", "-DAIVERSE_PORTABLE_PATHS=ON"]
        if sys.platform != "darwin":
            cmd.append("-DAIVERSE_VULKAN=ON")   # Android and desktop Vulkan exports configure the Vulkan block too
        r = subprocess.run(cmd, capture_output=True, text=True)
        out = (r.stdout + r.stderr).replace(tmp, "<export>").replace(ROOT, "<engine>")
        if r.returncode != 0:
            lines = out.splitlines()
            errors = []
            for i, line in enumerate(lines):   # each CMake error with the lines that name the file
                if line.startswith("CMake Error"):
                    errors += [l for l in lines[i:i + 5] if l.strip()] + [""]
            print("\n".join(errors[:80]) or out[-4000:])
            print(f"FAIL: the exported game sources ({', '.join(paths)}) do not configure; guard the target with "
                  "if(EXISTS ...) or add its files to exportSources")
            return 1
        print(f"exported sources configure: ok ({len(paths)} exported paths)")
        return 0
    finally:
        if a.keep:
            print("kept", tmp)
        else:
            shutil.rmtree(tmp, ignore_errors=True)


if __name__ == "__main__":
    sys.exit(main())
