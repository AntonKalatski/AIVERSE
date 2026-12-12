"""Signs Studio plugin builds (publisher side). See manager.py for what Studio checks.

  python3 tools/studio-plugins/sign.py keygen KEY_FILE                 new private key (base64, owner-only file); prints the public key
  python3 tools/studio-plugins/sign.py public KEY_FILE                 prints the public key of a private key
  python3 tools/studio-plugins/sign.py builds INDEX AUTHOR --into DIR  signs every build of AUTHOR's plugins (repository owner)
                                                                       listed in INDEX into DIR/<id>/signatures.json
  python3 tools/studio-plugins/sign.py builds INDEX AUTHOR             same, but writes the signatures into INDEX itself
  python3 tools/studio-plugins/sign.py apply INDEX DIR                 copies DIR/<id>/signatures.json into INDEX's builds

A signature covers id, version, target, archive sha256 and size, so it stays valid however often the catalog index is
regenerated: keep signatures.json in each plugin's folder of the catalog repository and run `apply` right after the
index is generated (CI). A signature whose build no longer matches (new archive, other size) is not copied.

The private key comes from KEY_FILE for keygen/public and from the AIVERSE_SIGNING_KEY environment variable (base64)
or --key KEY_FILE for builds. Put the author's public key under its "keys" in verified-authors.json. Never commit or
upload a private key.
"""
import argparse
import base64
import json
import os
from pathlib import Path
import sys

sys.dont_write_bytecode = True
HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent / "pkg"))
import aiverse_signing as signing  # noqa: E402
import manager  # noqa: E402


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


SIGNATURES = "signatures.json"
BUILD_FIELDS = ("version", "target", "sha256", "size")


def author_builds(index, author):
    for entry in index.get("plugins") or []:
        if not isinstance(entry, dict) or manager.github_owner(entry.get("repository")) != author.lower():
            continue
        if not manager.ID_RE.fullmatch(str(entry.get("id", ""))):
            continue
        for build in entry.get("builds") or []:
            if isinstance(build, dict) and isinstance(build.get("size"), int) and all(
                    isinstance(build.get(k), str) for k in BUILD_FIELDS[:3]):
                yield entry, build


def build_signature(seed, entry, build):
    return signing.b64(signing.sign(seed, signing.build_message(
        entry["id"], build["version"], build["target"], build["sha256"], build["size"])))


def read_signatures(path):
    try:
        data = json.loads(Path(path).read_bytes())
        return [b for b in data.get("builds") or [] if isinstance(b, dict)]
    except (OSError, ValueError, AttributeError):
        return []


def write_signatures(path, builds):
    path = Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    builds = sorted(builds, key=lambda b: (str(b.get("version")), str(b.get("target"))))
    path.write_text(json.dumps({"schema": 1, "builds": builds}, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")


def same_build(a, b):
    return all(a.get(k) == b.get(k) for k in BUILD_FIELDS)


def sign_builds(index_path, author, seed, into=None):
    """Signs AUTHOR's builds listed in INDEX: into DIR/<id>/signatures.json (merged, one per version and target)
    when `into` is given, else into the index's build entries. Returns the number of signed builds."""
    path = Path(index_path)
    index = json.loads(path.read_bytes())
    count = 0
    files = {}
    for entry, build in author_builds(index, author):
        signature = build_signature(seed, entry, build)
        count += 1
        if into is None:
            build["signature"] = signature
            continue
        target = Path(into) / entry["id"] / SIGNATURES
        if target not in files:
            files[target] = read_signatures(target)
        kept = [b for b in files[target] if (b.get("version"), b.get("target")) != (build["version"], build["target"])]
        files[target] = kept + [dict({k: build[k] for k in BUILD_FIELDS}, signature=signature)]
    if into is None:
        path.write_text(json.dumps(index, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
    for target, builds in files.items():
        write_signatures(target, builds)
    return count


def apply_signatures(index_path, root):
    """Copies the signature of each build listed in ROOT/<id>/signatures.json into INDEX when the build still matches
    (version, target, sha256, size). Signatures are not checked here: Studio verifies them against its own keys."""
    path = Path(index_path)
    index = json.loads(path.read_bytes())
    count = 0
    for entry in index.get("plugins") or []:
        if not isinstance(entry, dict) or not manager.ID_RE.fullmatch(str(entry.get("id", ""))):
            continue
        signed = read_signatures(Path(root) / entry["id"] / SIGNATURES)
        for build in entry.get("builds") or []:
            if not isinstance(build, dict):
                continue
            match = next((b for b in signed if same_build(b, build) and isinstance(b.get("signature"), str)), None)
            if match:
                build["signature"] = match["signature"]
                count += 1
    path.write_text(json.dumps(index, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
    return count


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("command", choices=("keygen", "public", "builds", "apply"))
    parser.add_argument("path")
    parser.add_argument("arg", nargs="?", help="builds: the author's GitHub account; apply: the catalog folder")
    parser.add_argument("--key")
    parser.add_argument("--into", help="builds: catalog folder that holds one folder per plugin id")
    args = parser.parse_args(argv)
    if args.command == "keygen":
        print(keygen(args.path))
    elif args.command == "public":
        print(signing.b64(signing.public_key(read_key(args.path))))
    elif args.command == "builds":
        if not args.arg:
            raise SystemExit("builds needs the author's GitHub account")
        print(sign_builds(args.path, args.arg, key_from(args), args.into), "builds signed")
    else:
        if not args.arg:
            raise SystemExit("apply needs the catalog folder")
        print(apply_signatures(args.path, args.arg), "signatures applied")

if __name__ == "__main__":
    main()
