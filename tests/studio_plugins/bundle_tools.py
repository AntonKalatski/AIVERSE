"""The packaged Studio's Plugin Manager Python runs from Resources/tools/{pkg,studio-plugins} with only the files
apps/studio-native/CMakeLists.txt stages. Stage exactly those lists into a temporary folder and run them isolated
(python -I: no source tree, cwd or PYTHONPATH on the import path), so a new import that is not staged fails here
instead of in the shipped app ("invalid Python response")."""
import argparse
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]


def staged(name):
    text = (ROOT / "apps/studio-native/CMakeLists.txt").read_text(encoding="utf-8")
    match = re.search(r"set\(" + name + r"\s+([^)]*)\)", text)
    assert match, name + " not set in apps/studio-native/CMakeLists.txt"
    return match.group(1).split()


parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--resources", type=Path, help="Check the actual staged Studio tools without copying from source")
args = parser.parse_args()
if not __debug__:
    parser.error("Studio bundle tests require Python assertions")

with tempfile.TemporaryDirectory() as tmp:
    resources = args.resources.resolve() if args.resources else Path(tmp) / "Resources"
    for folder, name in (("pkg", "AIVERSE_STUDIO_PKG_TOOLS"), ("studio-plugins", "AIVERSE_STUDIO_PLUGIN_TOOLS")):
        destination = resources / "tools" / folder
        if not args.resources:
            destination.mkdir(parents=True)
        for file in staged(name):
            source = ROOT / "tools" / folder / file
            target = destination / file
            if args.resources:
                if not target.is_file() or target.read_bytes() != source.read_bytes():
                    raise RuntimeError(f"Missing or stale packaged Studio file: tools/{folder}/{file}")
            else:
                shutil.copy2(source, target)
    run = lambda *args, **kw: subprocess.run([sys.executable, "-I", "-B", *args], capture_output=True, text=True,
                                             encoding="utf-8", **kw)
    imported = run("-c", "import sys; sys.path.insert(0, sys.argv[1]); import aiverse_pkg, aiverse_signing",
                   str(resources / "tools" / "pkg"), cwd=tmp)
    assert imported.returncode == 0, imported.stderr
    env = dict(os.environ, AIVERSE_STUDIO_PLUGIN_HOME=str(Path(tmp) / "home"), AIVERSE_PACKAGES_OFFLINE="1")
    env.pop("AIVERSE_STUDIO_PLUGIN_CATALOG", None)
    env.pop("AIVERSE_STUDIO_TRUST_FILE", None)
    status = run(str(resources / "tools/studio-plugins/manager.py"), "--json", "status", cwd=tmp, env=env)
    assert status.returncode == 0 and status.stdout.strip(), status.stderr
    result = json.loads(status.stdout)["result"]
    assert result["plugins"] and result["signing"] is True, result
print("PASS packaged Studio Plugin Manager: offline catalog and signing enabled" if args.resources else
      "PASS studio bundle tools: staged Plugin Manager Python imports and runs in isolation")
