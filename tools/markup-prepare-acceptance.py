#!/usr/bin/env python3
"""Create a disposable synthetic MARKUP acceptance project outside the checkout."""
import argparse
import json
from pathlib import Path
import subprocess
import tempfile

SOURCE = "demos/client-command-controls"
FILES = (
    "game.json", "rules.json", "maps/controls.json",
    "models/portrait-animated.gltf", "models/portrait-static.gltf",
    "scripts/view/controls.lua", "ui/minimap-probe.png", "ui/shortcut-probe.png",
)
ROOT = Path(__file__).resolve().parents[1]


def git(*args):
    return subprocess.check_output(["git", "-C", str(ROOT), *args])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", required=True, type=Path,
                        help="Existing external scratch directory")
    args = parser.parse_args()
    root = args.root.resolve(strict=True)
    if not root.is_dir() or root == ROOT or ROOT in root.parents:
        parser.error("Choose an existing scratch directory outside the engine checkout")
    sha = git("rev-parse", "HEAD").decode("ascii").strip()
    # Read only known committed synthetic assets, never dirty project files.
    data = {name: git("show", sha + ":" + SOURCE + "/" + name) for name in FILES}
    game = json.loads(data["game.json"])
    map_data = json.loads(data["maps/controls.json"])
    scouts = [entity for entity in map_data["entities"]
              if entity.get("type") == "scout" and entity.get("owner") == 1]
    if len(scouts) != 1 or scouts[0].get("pos") != [8, 8]:
        raise SystemExit("Unexpected source fixture: expected one local scout at [8,8]")
    if game.get("module") != "game" or game.get("rules") != "rules.json":
        raise SystemExit("Unexpected source fixture project schema")
    game["id"] = "org.aiverse.demos.markup_acceptance"
    game["name"] = "MARKUP acceptance (synthetic)"
    data["game.json"] = (json.dumps(game, indent=2) + "\n").encode("utf-8")
    project = Path(tempfile.mkdtemp(prefix="markup-acceptance-", dir=root))
    for relative, content in data.items():
        dest = project / relative
        dest.parent.mkdir(parents=True, exist_ok=True)
        with dest.open("xb") as out:
            out.write(content)
    (project / "MARKUP_ACCEPTANCE.md").write_text(
        "# Synthetic MARKUP acceptance project\n\n"
        "Source engine commit: " + sha + "\n\n"
        "Deliberate defect: local scout begins at [8,8]; intended authored position is [10,8].\n"
        "Agent task: modify only maps/controls.json in this disposable project, changing that one position. "
        "Do not touch engine files, credentials, other projects or the network. "
        "Do not alter other map data. Reopen/restart the map to verify.\n",
        encoding="utf-8")
    print("Prepared synthetic project from", sha)
    print("Project:", project)
    print("Open this directory in Debug Studio; see docs/markup-interactive-acceptance.md.")


if __name__ == "__main__":
    main()
