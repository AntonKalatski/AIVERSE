"""Build the offline Metal comparison and encode one chapter per specimen."""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess as sp
import sys

src = Path(__file__).resolve().parent
root = src.parents[2]
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("build", type=Path, help="CMake directory on the build volume with the native libraries")
parser.add_argument("--frames", type=int, default=120, help="frames per chapter")
args = parser.parse_args()
build = args.build.resolve()
sys.path.insert(0, str(root / "tools" / "env"))
from build_volume import build_volume  # noqa: E402
volume = build_volume()
if args.frames < 1 or volume is None or not build.is_relative_to(volume.resolve() / "AIVERSE-builds"):
    parser.error("Use a build under $BUILD_VOLUME/AIVERSE-builds and a positive frame count")
work = build / "showcase"
maps = work / "scans"
maps.mkdir(parents=True, exist_ok=True)


def run(*cmd):
    sp.run(cmd, cwd=work, check=True)


for name, (url, digest) in json.loads((src / "sources.json").read_text()).items():
    path = maps / (name + ".src")
    if not path.exists():
        run("curl", "-fsSL", "--retry", "2", url, "-o", path.with_suffix(".part"))
        path.with_suffix(".part").replace(path)
    if hashlib.sha256(path.read_bytes()).hexdigest() != digest:
        raise ValueError(f"Unexpected scan content in {path}")
    run("ffmpeg", "-v", "error", "-y", "-i", path, "-vf", "scale=256:256:flags=lanczos",
        "-pix_fmt", "rgb24", "-f", "rawvideo", path.with_suffix(".raw"))

cpp = ["clang++", "-std=c++20", "-O3"]
run(*cpp, "-arch", "x86_64", "-mmacosx-version-min=15.6", "-I", root, src / "sample.cpp",
    *(build / f"libaiverse_{name}.a" for name in ("models", "macro", "engine")), "-o", "sample")
run("./sample")
catalog = work / "catalog.txt"
rows = {line.split()[0]: line for line in catalog.read_text().splitlines()}
order = "leaf grass bark wood sand stone brushed_metal fabric concrete brick asphalt plaster leather cork paper rubber wood"
catalog.write_text("".join(rows["macro_" + key] + "\n" for key in order.split()))
run(*cpp, "-fobjc-arc", "-framework", "Foundation", "-framework", "CoreGraphics",
    "-framework", "CoreText", "-framework", "Metal", src / "render.mm", "-o", "render")
with sp.Popen(["./render", str(args.frames)], cwd=work, stdout=sp.PIPE) as renderer:
    try:
        sp.run(["ffmpeg", "-v", "error", "-f", "rawvideo", "-pix_fmt", "rgba", "-s", "1920x1080",
                "-r", "24", "-i", "-", "-c:v", "h264_videotoolbox", "-b:v", "11M", "-pix_fmt",
                "yuv420p", "-movflags", "+faststart", "-y", f"comparison-{args.frames}.mp4"],
               stdin=renderer.stdout, cwd=work, check=True)
    finally:
        renderer.stdout.close()
    if renderer.wait():
        raise RuntimeError("Metal capture failed")
