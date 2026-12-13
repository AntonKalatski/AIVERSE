"""Stage the proposed homepage, portable browser player and desktop downloads."""
import argparse
import json
from pathlib import Path
import re
import shutil
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools" / "web"))
from stage_static import split_data  # noqa: E402


def stage(player, output, mac, windows):
    sources = Path(__file__).parent
    output.mkdir(parents=True, exist_ok=True)
    for path in (sources / "homepage").iterdir():
        shutil.copy2(path, output / path.name)
    page = output / "index.html"
    html = page.read_text().replace("../web-build/", "web-build/")
    downloads = output / "downloads"
    downloads.mkdir(exist_ok=True)
    for archive in (mac, windows):
        if archive:
            shutil.copy2(archive, downloads / archive.name)
    html = html.replace("../AIVERSE-Museum-MACRO-macOS-arm64.zip", "downloads/" + mac.name)
    if windows:
        html = html.replace("https://github.com/chromealex/AIVERSE/actions/runs/46942011212",
                            "downloads/" + windows.name).replace(" · артефакты сборки", "")
    page.write_text(html)
    target = output / "web-build"
    target.mkdir(exist_ok=True)
    for name in ("index.js", "index.wasm"):
        shutil.copy2(player / name, target / name)
    shutil.copytree(player / "museum-chunks", target / "museum-chunks", dirs_exist_ok=True)
    for path in (sources / "web").iterdir():
        shutil.copy2(path, target / path.name)
    html, count = re.subn(r'(<script\b[^>]*\bsrc=)(["\']?)index\.js\2', r'\1"start.js"',
                          (player / "index.html").read_text())
    if count != 1:
        raise ValueError("unrecognized Emscripten script entry")
    (target / "index.html").write_text(html)
    # Same content-addressed parts as tools/web/stage_static.py (the museum keeps its own start.js texts).
    (target / "startup.json").write_text(json.dumps(split_data(player / "index.data", target, 8 * 1024 * 1024)))
    (output / "_headers").write_text("/web-build/*\n  Cross-Origin-Opener-Policy: same-origin\n  Cross-Origin-Embedder-Policy: require-corp\n")


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("player", type=Path)
    p.add_argument("output", type=Path)
    p.add_argument("--mac", type=Path, required=True)
    p.add_argument("--windows", type=Path)
    args = p.parse_args()
    stage(args.player, args.output, args.mac, args.windows)
