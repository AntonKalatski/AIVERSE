#!/usr/bin/env python3
"""Player mod author tool (docs/mods.md).

  python3 tools/mods/aiverse_mod.py keygen KEY_FILE            new private key (owner-only file); prints the public key
  python3 tools/mods/aiverse_mod.py public KEY_FILE            the public key of a private key file
  python3 tools/mods/aiverse_mod.py new DIR --id ID --game GAME [--title T] [--game-range ">=1.0.0 <2.0.0"]
  python3 tools/mods/aiverse_mod.py manifest DIR               list every file of the mod with its SHA-256 and the
                                                               permissions the files need (rewrites mod.json)
  python3 tools/mods/aiverse_mod.py sign DIR [--key KEY_FILE]  writes DIR/mod.sig (key from --key or AIVERSE_SIGNING_KEY)
  python3 tools/mods/aiverse_mod.py verify DIR [--trust FILE]  checks digests, rules and the signature; with --trust
                                                               (verified-authors.json format) says whether the game
                                                               would trust it
  python3 tools/mods/aiverse_mod.py pack DIR OUT.zip           a zip players unpack into their mods folder

Keys are the same Ed25519 keys as Studio plugin signing (tools/studio-plugins/sign.py): one author key signs both.
The game checks mod.sig natively (engine/mods/Ed25519.cpp) over:
  aiverse-mod-1 \\n <game id> \\n <mod id> \\n <version> \\n <sha256 of mod.json bytes>
Never commit a private key file.
"""
import argparse
import base64
import hashlib
import json
import os
from pathlib import Path
import re
import sys
import zipfile

sys.dont_write_bytecode = True
HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent / "pkg"))
import aiverse_signing as signing  # noqa: E402

ABI = "aiverse-game-mod-1"
PERMISSIONS = ("assets", "data", "ui", "logic")
ID_RE = re.compile(r"^[a-z0-9][a-z0-9._-]{0,63}$")
RESERVED_PREFIXES = ("native/", "mods/", "protected-keys/")


def reserved(content):
    low = content.lower()
    return low == "game.json" or low.startswith(RESERVED_PREFIXES) or low.endswith((".rpak", ".rpkc"))


def valid_path(p):
    if not p or len(p) > 240 or p.startswith("/") or p.endswith("/") or "\\" in p or ":" in p:
        return False
    return all(seg not in ("", ".", "..") for seg in p.split("/"))


def permission_for(path):
    """Same rules as engine/mods/Mods.cpp permissionForFile; None when no mod may ship the file."""
    if not valid_path(path):
        return None
    low = path.lower()
    if low.startswith("files/"):
        content = path[6:]
        if not content or reserved(content):
            return None
        if content.lower().startswith("ui/"):
            return "ui"
        if low.endswith(".lua"):
            return None
        return "data" if low.endswith(".json") else "assets"
    if low.startswith("patches/"):
        content = path[8:]
        if not content or reserved(content) or not low.endswith(".json"):
            return None
        return "ui" if content.lower().startswith("ui/") else "data"
    if low.startswith("logic/"):
        name = path[6:]
        if "/" in name or not name.endswith(".twin.lua"):
            return None
        return "logic" if ID_RE.match(name[:-9]) else None
    return None


def sha256(data):
    return hashlib.sha256(data).hexdigest()


def read_manifest(d):
    path = Path(d) / "mod.json"
    if not path.is_file():
        raise SystemExit(f"{path.name} not found")
    return json.loads(path.read_text(encoding="utf-8"))


def mod_files(d):
    d = Path(d)
    out = []
    for p in sorted(d.rglob("*")):
        if not p.is_file():
            continue
        rel = p.relative_to(d).as_posix()
        if rel in ("mod.json", "mod.sig", "order.json"):
            continue
        out.append(rel)
    return out


def check(d, manifest=None):
    """Problems of a mod folder (empty list when it is valid)."""
    d = Path(d)
    m = manifest if manifest is not None else read_manifest(d)
    problems = []
    if m.get("abi") != ABI:
        problems.append(f'abi must be "{ABI}"')
    if not ID_RE.match(str(m.get("id", ""))):
        problems.append("id must be 1-64 characters a-z 0-9 - _ .")
    if not re.match(r"^\d+(\.\d+){0,2}([-+].*)?$", str(m.get("version", ""))):
        problems.append("version must be a semantic version")
    game = m.get("game")
    if not (isinstance(game, str) and game) and not (isinstance(game, dict) and game.get("id")):
        problems.append("game (the game id) is required")
    perms = set(m.get("permissions", []))
    for p in perms - set(PERMISSIONS):
        problems.append(f"unknown permission {p}")
    files = m.get("files", {})
    if not isinstance(files, dict):
        return problems + ["files must be an object"]
    for rel, digest in files.items():
        mounted = rel.startswith(("files/", "patches/", "logic/"))
        if mounted:
            need = permission_for(rel)
            if need is None:
                problems.append(f"a mod may not ship {rel}")
                continue
            if need not in perms:
                problems.append(f"{rel} needs the permission {need}")
        elif "/" in rel:
            problems.append(f"{rel} is outside files/, patches/ and logic/")
        f = d / rel
        if not f.is_file():
            problems.append(f"missing file {rel}")
        elif sha256(f.read_bytes()) != str(digest).lower():
            problems.append(f"{rel} does not match its SHA-256")
    for rel in mod_files(d):
        if rel not in files:
            problems.append(f"{rel} is not listed in mod.json (run: manifest)")
    return problems


def game_id(m):
    g = m.get("game")
    return g if isinstance(g, str) else g.get("id", "")


def signed_message(m, manifest_bytes):
    return "\n".join(["aiverse-mod-1", game_id(m), m["id"], m["version"], sha256(manifest_bytes)]).encode()


def read_key(path):
    seed = signing.unb64(Path(path).read_text(encoding="ascii").strip(), 32)
    if seed is None:
        raise SystemExit("Not a private key file")
    return seed


def key_from(args):
    if args.key:
        return read_key(args.key)
    seed = signing.unb64(os.environ.get("AIVERSE_SIGNING_KEY", ""), 32)
    if seed is None:
        raise SystemExit("Set AIVERSE_SIGNING_KEY or pass --key KEY_FILE")
    return seed


def keygen(path):
    path = Path(path)
    if path.exists():
        raise SystemExit("Refusing to overwrite an existing key file")
    seed = os.urandom(32)
    fd = os.open(path, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600)
    with os.fdopen(fd, "w", encoding="ascii") as f:
        f.write(base64.b64encode(seed).decode() + "\n")
    return signing.b64(signing.public_key(seed))


def new(d, mod_id, game, title=None, game_range=None):
    d = Path(d)
    if (d / "mod.json").exists():
        raise SystemExit("mod.json already exists")
    if not ID_RE.match(mod_id):
        raise SystemExit("id must be 1-64 characters a-z 0-9 - _ .")
    for sub in ("files", "patches", "logic"):
        (d / sub).mkdir(parents=True, exist_ok=True)
    m = {"abi": ABI, "id": mod_id, "version": "1.0.0", "title": title or mod_id,
         "game": {"id": game, **({"version": game_range} if game_range else {})}, "permissions": [], "files": {}}
    (d / "mod.json").write_text(json.dumps(m, indent=2) + "\n", encoding="utf-8")
    return m


def manifest(d):
    d = Path(d)
    m = read_manifest(d)
    files, need = {}, set()
    for rel in mod_files(d):
        if rel.startswith(("files/", "patches/", "logic/")):
            p = permission_for(rel)
            if p is None:
                raise SystemExit(f"a mod may not ship {rel}")
            need.add(p)
        elif "/" in rel:
            raise SystemExit(f"{rel} is outside files/, patches/ and logic/")
        files[rel] = sha256((d / rel).read_bytes())
    m["files"] = files
    m["permissions"] = [p for p in PERMISSIONS if p in need]
    text = json.dumps(m, indent=2) + "\n"
    stale = (d / "mod.sig").exists() and (d / "mod.json").read_text(encoding="utf-8") != text
    (d / "mod.json").write_text(text, encoding="utf-8")
    return m, stale


def sign(d, seed):
    d = Path(d)
    problems = check(d)
    if problems:
        raise SystemExit("Not signed: " + "; ".join(problems))
    raw = (d / "mod.json").read_bytes()
    m = json.loads(raw)
    sig = signing.sign(seed, signed_message(m, raw))
    out = {"schema": 1, "key": signing.b64(signing.public_key(seed)), "signature": signing.b64(sig)}
    (d / "mod.sig").write_text(json.dumps(out, indent=2) + "\n", encoding="utf-8")
    return out


def verify(d, trust=None):
    d = Path(d)
    problems = check(d)
    result = {"valid": not problems, "problems": problems, "signed": False, "trusted": False}
    sig_path = d / "mod.sig"
    if sig_path.is_file():
        raw = (d / "mod.json").read_bytes()
        m = json.loads(raw)
        sig = json.loads(sig_path.read_text(encoding="utf-8"))
        ok = signing.verify_b64(sig.get("key"), signed_message(m, raw), sig.get("signature"))
        result["signed"] = ok
        if not ok:
            result["valid"] = False
            result["problems"].append("mod.sig does not match this mod")
        elif trust:
            for author in json.loads(Path(trust).read_text(encoding="utf-8")).get("authors", []):
                if sig.get("key") in author.get("keys", []):
                    result["trusted"] = True
                    result["author"] = author.get("name") or author.get("github")
    return result


def pack(d, out):
    d = Path(d)
    problems = check(d)
    if problems:
        raise SystemExit("Not packed: " + "; ".join(problems))
    m = read_manifest(d)
    out = Path(out)
    if out.exists():
        raise SystemExit("Refusing to overwrite " + out.name)
    names = ["mod.json"] + (["mod.sig"] if (d / "mod.sig").is_file() else []) + sorted(m["files"])
    with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as z:
        for rel in names:
            info = zipfile.ZipInfo(f"{m['id']}/{rel}", date_time=(2020, 1, 1, 0, 0, 0))   # reproducible archive
            info.compress_type = zipfile.ZIP_DEFLATED
            z.writestr(info, (d / rel).read_bytes())
    return names


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("command", choices=("keygen", "public", "new", "manifest", "sign", "verify", "pack"))
    parser.add_argument("path")
    parser.add_argument("out", nargs="?")
    parser.add_argument("--key")
    parser.add_argument("--trust")
    parser.add_argument("--id")
    parser.add_argument("--game")
    parser.add_argument("--title")
    parser.add_argument("--game-range")
    args = parser.parse_args(argv)
    if args.command == "keygen":
        print(keygen(args.path))
    elif args.command == "public":
        print(signing.b64(signing.public_key(read_key(args.path))))
    elif args.command == "new":
        if not args.id or not args.game:
            raise SystemExit("new needs --id and --game")
        new(args.path, args.id, args.game, args.title, args.game_range)
        print("created mod.json")
    elif args.command == "manifest":
        m, stale = manifest(args.path)
        print(f"{len(m['files'])} files, permissions: {', '.join(m['permissions']) or 'none'}")
        if stale:
            print("mod.sig no longer matches: sign again")
    elif args.command == "sign":
        print("signed with " + sign(args.path, key_from(args))["key"])
    elif args.command == "verify":
        r = verify(args.path, args.trust)
        print(json.dumps(r, indent=2))
        return 0 if r["valid"] else 1
    elif args.command == "pack":
        if not args.out:
            raise SystemExit("pack needs OUT.zip")
        print(f"{len(pack(args.path, args.out))} files")
    return 0


if __name__ == "__main__":
    sys.exit(main())
