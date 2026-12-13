"""Studio plugin developer helpers (aiverse-studio-plugin-1). See docs/handoff/studio-html5/plugin-extensions.md.

  python3 tools/studio-plugins/sdk.py digest FOLDER        rewrites plugin.json "files" with the sha256 of each listed
                                                           file plus the entry files (ui, style, native)
  python3 tools/studio-plugins/sdk.py check FOLDER         validates plugin.json and every digest, as Studio does
  python3 tools/studio-plugins/sdk.py pack FOLDER OUT.zip  release archive <id>/plugin.json + files (catalog format);
                                                           prints size and sha256 for the catalog listing

Dev mode in Plugin Manager installs FOLDER directly; run `digest` after each edit, then "Reload from folder".
"""
import argparse
import hashlib
import json
from pathlib import Path
import sys
import tempfile
import zipfile

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parent))
import manager  # noqa: E402


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for block in iter(lambda: f.read(1 << 20), b""):
            h.update(block)
    return h.hexdigest()


def read_info(folder):
    path = Path(folder) / "plugin.json"
    info = json.loads(path.read_bytes())
    if not isinstance(info, dict) or info.get("abi") != manager.PLUGIN_ABI:
        raise SystemExit("plugin.json must use abi " + manager.PLUGIN_ABI)
    return path, info


def digest(folder):
    """Fills "files" for the files it already lists and the entry files; returns the file names."""
    path, info = read_info(folder)
    entry = info.get("entry") or {}
    names = set((info.get("files") or {}).keys())
    names |= {n for n in (entry.get("ui"), entry.get("style"), *(entry.get("native") or {}).values()) if n}
    files = {}
    for name in sorted(names):
        file = Path(folder) / name
        if not manager.FILE_RE.fullmatch(name) or file.is_symlink() or not file.is_file():
            raise SystemExit("Missing or invalid plugin file: " + name)
        files[name] = sha256(file)
    info["files"] = files
    path.write_text(json.dumps(info, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
    return list(files)


def check(folder):
    """Stages the folder the way Dev mode does and verifies it; returns (id, version)."""
    folder = Path(folder).resolve()
    _, manifest = manager.local_folder(str(folder))
    with tempfile.TemporaryDirectory() as temp:
        plugin_id, info, _ = manager.stage_folder(folder, manifest, Path(temp))
    return plugin_id, info["version"]


def pack(folder, out):
    folder = Path(folder).resolve()
    _, manifest = manager.local_folder(str(folder))
    with tempfile.TemporaryDirectory() as temp:
        plugin_id, _, stage = manager.stage_folder(folder, manifest, Path(temp))
        out = Path(out)
        with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as z:
            for file in sorted(stage.iterdir()):
                z.write(file, plugin_id + "/" + file.name)
    return out.stat().st_size, sha256(out)


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("command", choices=("digest", "check", "pack"))
    parser.add_argument("folder")
    parser.add_argument("out", nargs="?")
    args = parser.parse_args(argv)
    try:
        if args.command == "digest":
            print("files:", ", ".join(digest(args.folder)))
        elif args.command == "check":
            plugin_id, version = check(args.folder)
            print("ok", plugin_id, version)
        else:
            if not args.out:
                raise SystemExit("pack needs OUT.zip")
            size, sha = pack(args.folder, args.out)
            print(json.dumps({"archive": Path(args.out).name, "size": size, "sha256": sha}))
    except (ValueError, OSError, KeyError) as error:
        raise SystemExit(str(error))


if __name__ == "__main__":
    main()
