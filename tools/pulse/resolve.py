#!/usr/bin/env python3
"""Find local source candidates for PULSE scopes. No imports or execution of game code.

    python3 tools/pulse/resolve.py ecs.movement resource.type.0 --project GAME --engine ENGINE

The caller selects the matching checkouts. Labels are lookup keys only. Use
the exact same revisions, script names and type ordering as the captured build.
"""
from __future__ import annotations

import argparse
import json
import os
from pathlib import Path
import re
import stat
import sys


LUA = re.compile(r"lua\.(sim|view|ui)\.([0-9a-f]{16})\.L([1-9][0-9]{0,8})")
ECS = re.compile(r"ecs\.(?:id\.([0-9a-f]{16})|([A-Za-z_][A-Za-z0-9_-]*(?:\.[A-Za-z0-9_-]+)*))")
TYPE = re.compile(r"(?:resource\.)?type\.(0|[1-9][0-9]{0,4})")
REGISTRATION = re.compile(
    rb'(?:\.|->)\s*(?:addSystem\s*\(|insertSystem\s*\([^,\n]{1,128},)'
    rb'\s*(?:SystemAccess\s*::\s*named\s*\(\s*)?"([^"\\\r\n]{1,256})"')
CPP = {".cpp", ".cc", ".cxx", ".h", ".hpp", ".inc", ".mm"}


def _id(data):
    value = 14695981039346656037
    for byte in data:
        value = ((value ^ byte) * 1099511628211) & 0xffffffffffffffff
    return f"{value:016x}"


def _plain(info):
    return not (stat.S_ISLNK(info.st_mode) or
                getattr(info, "st_file_attributes", 0) & stat.FILE_ATTRIBUTE_REPARSE_POINT)


def _root(path):
    selected = Path(path)
    if not _plain(selected.lstat()) or not selected.is_dir():
        raise ValueError
    root = selected.resolve(strict=True)
    if root == root.parent:
        raise ValueError
    return root


def _manifest_object(pairs):
    result = dict(pairs)
    if len(result) != len(pairs):
        raise ValueError
    return result


class _Scan:
    """Bound work on each explicit root. Never follow links or open special files."""
    def __init__(self, path):
        self.root = _root(path)
        self.bytes = 64 << 20
        self.entries = 32768
        self.limited = False

    def read(self, file, maximum=2 << 20):
        info = file.lstat()
        if not _plain(info) or not stat.S_ISREG(info.st_mode) or info.st_nlink != 1:
            return None
        if info.st_size > min(maximum, self.bytes):
            self.limited = True
            return None
        if file.resolve(strict=True) != file:
            return None
        flags = os.O_RDONLY | getattr(os, "O_NOFOLLOW", 0) | getattr(os, "O_NONBLOCK", 0)
        with os.fdopen(os.open(file, flags | getattr(os, "O_BINARY", 0)), "rb") as stream:
            if not os.path.samestat(info, os.fstat(stream.fileno())):
                return None
            data = stream.read(info.st_size + 1)
        self.bytes -= len(data)
        return data if len(data) == info.st_size else None

    def document(self, name):
        data = self.read(self.root / name, 4 << 20)
        if data is None:
            raise ValueError
        text = data.decode("utf-8-sig")
        try:
            doc = json.loads(text, object_pairs_hook=_manifest_object)
        except json.JSONDecodeError:
            # Official templates use the same commented manifests as asset packs.
            # Only import the engine tool, never a module from the game directory.
            package = Path(__file__).resolve().parents[1] / "pkg"
            if not (package / "asset_packs.py").is_file():
                raise ValueError("missing template reader")
            sys.path.insert(0, str(package))
            try:
                from asset_packs import strip_comments
            finally:
                sys.path.pop(0)
            doc = json.loads(strip_comments(text), object_pairs_hook=_manifest_object)
        if not isinstance(doc, dict):
            raise ValueError
        return doc, data

    def files(self, directory, depth=0):
        info = directory.lstat()
        if not _plain(info) or not stat.S_ISDIR(info.st_mode) or directory.resolve() != directory:
            return
        if depth > 16:
            self.limited = True
            return
        with os.scandir(directory) as entries:
            for entry in entries:
                if not self.entries:
                    self.limited = True
                    return
                self.entries -= 1
                name = entry.name
                if (name.startswith(".") or not name.isprintable() or ":" in name or "\\" in name
                        or name in {"build", "Builds", "node_modules", "third_party", "__pycache__"}):
                    continue
                info = entry.stat(follow_symlinks=False)
                if not _plain(info):
                    continue
                path = directory / name
                if stat.S_ISDIR(info.st_mode):
                    yield from self.files(path, depth + 1)
                elif stat.S_ISREG(info.st_mode):
                    # Windows DirEntry.stat can report zero links. read() checks
                    # the real link count with lstat before opening each file.
                    yield path


def _rules(project, manifest, indices, add):
    # loadRules uses insertion order. Do not follow include paths, run a
    # composition pipeline or guess the indices of generated types.
    if not indices or manifest.get("rules", "rules.json") != "rules.json":
        return
    try:
        doc, data = project.document("rules.json")
    except (OSError, ValueError, RecursionError):
        return
    types = doc.get("types")
    if ("include" in doc or "designs" in doc or not isinstance(types, dict)
            or any(not isinstance(item, dict) or "abstract" in item or "extends" in item
                   for item in types.values())):
        return
    for index, key in enumerate(types):
        if index not in indices:
            continue
        hint = {"root": "project", "path": "rules.json", "member": "types", "index": index}
        # Give a line only for a unique literal key. Never echo a type name,
        # model URI, source text or other game data.
        marker = json.dumps(key, ensure_ascii=False).encode()
        at = data.find(marker)
        if at >= 0 and data.count(marker) == 1 and data[at + len(marker):].lstrip().startswith(b":"):
            hint["line"] = data.count(b"\n", 0, at) + 1
        for label in indices[index]:
            add(label, hint)


def _sources(scan, role, lua, systems, add):
    base = scan.root if role == "project" else scan.root / "engine"
    if not _plain(base.lstat()) or not base.is_dir():
        raise ValueError
    for path in scan.files(base):
        if not (lua and path.suffix == ".lua" or systems and path.suffix in CPP):
            continue
        relative = path.relative_to(scan.root).as_posix()
        if path.suffix == ".lua":
            chunk = relative
            if role == "engine":
                if relative.startswith("engine/game/lua/"):
                    chunk = "std/" + relative[len("engine/game/lua/"):]
                elif relative.startswith("engine/assets/ui/"):
                    chunk = "engine/ui/" + relative[len("engine/assets/ui/"):]
                else:
                    continue
            if len(chunk.encode()) > 256:
                continue
            candidates = lua.get(_id(chunk.encode()), ())
            if candidates:
                data = scan.read(path)
                if data:
                    lines = data.count(b"\n") + int(not data.endswith(b"\n"))
                    for label, line in candidates:
                        if line <= lines:
                            add(label, {"root": role, "path": relative, "line": line})
        else:
            data = scan.read(path)
            if not data or not (b"addSystem" in data or b"insertSystem" in data):
                continue
            previous, line = 0, 1
            for match in REGISTRATION.finditer(data):
                labels = systems.get(_id(match[1]))
                if labels:
                    line += data.count(b"\n", previous, match.start(1))
                    previous = match.start(1)
                    for label in labels:
                        add(label, {"root": role, "path": relative, "line": line})


def resolve(labels, project, engine=None):
    if not 1 <= len(labels) <= 32:
        raise ValueError
    lua, systems, indices, results = {}, {}, {}, {}
    for label in labels:
        if len(label) > 63:
            raise ValueError
        if label in results:
            continue
        results[label] = []
        if match := LUA.fullmatch(label):
            lua.setdefault(match[2], []).append((label, int(match[3])))
        elif match := ECS.fullmatch(label):
            if match[2] and match[2].startswith("id."):
                raise ValueError
            key = match[1] or _id(match[2].encode())
            systems.setdefault(key, []).append(label)
        elif (match := TYPE.fullmatch(label)) and int(match[1]) <= 65535:
            indices.setdefault(int(match[1]), []).append(label)
        else:
            raise ValueError

    limited = False

    def add(label, hint):
        nonlocal limited
        if len(results[label]) < 8:
            results[label].append(hint)
        else:
            limited = True

    game = _Scan(project)
    manifest, _ = game.document("game.json")
    _rules(game, manifest, indices, add)
    if lua or systems:
        _sources(game, "project", lua, systems, add)
        if engine is not None:
            source = _Scan(engine)
            _sources(source, "engine", lua, systems, add)
            limited |= source.limited
    for hints in results.values():
        hints.sort(key=lambda h: (h["root"], h["path"], h.get("line", 0)))
    return {"schema": 1, "limited": limited or game.limited, "candidates": results}


class _Parser(argparse.ArgumentParser):
    def error(self, message):
        raise ValueError  # keep rejected arguments and machine paths out of output


def main():
    parser = _Parser(prog="resolve.py", description=__doc__, allow_abbrev=False)
    parser.add_argument("labels", nargs="+")
    parser.add_argument("--project", required=True, help="local project root containing game.json")
    parser.add_argument("--engine", help="optional matching local engine checkout")
    try:
        args = parser.parse_args()
        print(json.dumps(resolve(args.labels, args.project, args.engine), ensure_ascii=True))
        return 0
    except (ValueError, OSError, RuntimeError, OverflowError):
        print("PULSE source lookup refused. Check scope labels and local project roots.", file=sys.stderr)
        return 2


if __name__ == "__main__":
    sys.exit(main())
