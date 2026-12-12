#!/usr/bin/env python3
"""Carry an accepted LivePatch edit into the project's next build (docs/livepatch.md, Stages 30 and 34).

Takes the recorded project patch (a bundle from native_module.py --bundle, or livepatch_get_project_patch) and, in
the project's git working copy:
  1. checks the bundle with the bridge rules (repo-relative paths, no binaries, no gameplay Lua outside ui/);
  2. refuses when the project has uncommitted changes;
  3. creates branch livepatch/<patch id> from HEAD and applies the diff (git apply --check first);
  4. verifies every staged Git blob's exact sha256 and size; permits only Git's LF-to-CRLF checkout representation;
  5. commits (reviewable branch; never pushes, never touches main);
  6. optionally runs the build/test command (--build-cmd, argv form, run in the project folder) and reports
     carried_over with a build id only when it exits 0; otherwise the patch stays applied.
Prints {"patch_id","status","commit_sha","build","branch"}. With --store and --token (a local bridge store) it also
records the result with mark_project_patch; otherwise report it with livepatch_mark_project_patch.

  carry_over.py --project DIR --patch-id HEX32 --bundle bundle.json [--build-cmd "cmake --build b --target x"]
"""
import argparse
import base64
import hashlib
import json
import pathlib
import shlex
import subprocess
import sys
import time

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
from store import BridgeError, Store, hex_id, project_path, target_id, twin_with_cpp  # noqa: E402


class CarryError(RuntimeError):
    pass


def git(cwd, *args, check=True, stdin=None):
    r = subprocess.run(["git", *args], cwd=cwd, input=stdin, capture_output=True)
    if check and r.returncode != 0:
        raise CarryError(f"git {args[0]}: {r.stderr.decode(errors='replace').strip()}")
    return r


def check_bundle(bundle):
    files = bundle.get("files")
    if not isinstance(files, list) or not files:
        raise CarryError("bundle has no files")
    for f in files:
        if not isinstance(f, dict) or set(f) != {"path", "sha256", "bytes"} or not project_path(f["path"]) \
                or not hex_id(f["sha256"], 64) or type(f["bytes"]) is not int:
            raise CarryError(f"invalid manifest entry {f!r}")
        if f["path"].endswith(".lua") and not f["path"].startswith("ui/") and not twin_with_cpp(f["path"], files):
            raise CarryError("gameplay Lua is not a valid final form; port it to a C++ native module "
                             "(a native/<module>/<id>.twin.lua Lua twin travels only with that module's C++ change)")
        if f["path"].endswith((".dll", ".dylib", ".so", ".exe", ".a", ".o")):
            raise CarryError("binaries are not project patches")
    try:
        diff = base64.b64decode(bundle.get("diff_base64", ""), validate=True)
    except ValueError as e:
        raise CarryError("invalid diff encoding") from e
    if not diff:
        raise CarryError("empty diff")
    return files, diff


def matches_manifest(entry, indexed, working):
    """The manifest names committed bytes, not platform checkout line endings."""
    if len(indexed) != entry["bytes"] or hashlib.sha256(indexed).hexdigest() != entry["sha256"]:
        return False
    if working is None:
        return False
    if working == indexed:
        return True
    # Allow exactly one conventional checkout transformation. Never normalize
    # the manifest/index, strip whitespace, or accept arbitrary clean filters.
    return (b"\r" not in indexed and b"\0" not in indexed
            and working == indexed.replace(b"\n", b"\r\n"))


def carry(project, patch_id, bundle, build_cmd=None, build_id=None, run=subprocess.run):
    if not hex_id(patch_id, 32):
        raise CarryError("patch id: 32 lowercase hex digits")
    project = pathlib.Path(project).resolve()
    files, diff = check_bundle(bundle)
    # Bundles name project-relative files, even when the project is nested
    # inside a larger working tree. Do not rely on git apply's cwd/prefix
    # handling, which differs between Git versions.
    root = pathlib.Path(git(project, "rev-parse", "--show-toplevel").stdout.decode().strip()).resolve()
    prefix = project.relative_to(root).as_posix()
    prefix = "" if prefix == "." else prefix + "/"
    expected = {prefix + f["path"] for f in files}
    if len(expected) != len(files):
        raise CarryError("duplicate manifest path")
    # A Git commit consumes the whole index, not just the project folder.
    if git(root, "status", "--porcelain", "--untracked-files=all").stdout.strip():
        raise CarryError("the repository has uncommitted changes; commit or stash them first")
    branch = f"livepatch/{patch_id}"
    if git(root, "rev-parse", "--verify", "--quiet", branch, check=False).returncode == 0:
        raise CarryError(f"branch {branch} already exists")
    apply_args = ["apply", "--whitespace=nowarn"]
    if prefix:
        apply_args.append("--directory=" + prefix.rstrip("/"))
    # Refuse extra/missing paths before any working tree or branch mutation.
    stats = git(root, *apply_args, "--numstat", "-z", "-", stdin=diff).stdout
    actual = []
    for row in stats.split(b"\0"):
        if not row:
            continue
        parts = row.split(b"\t", 2)
        if len(parts) != 3 or not parts[2]:
            raise CarryError("unsupported diff path record")
        actual.append(parts[2].decode("utf-8"))
    if len(actual) != len(expected) or set(actual) != expected:
        raise CarryError("diff paths do not match the manifest")
    r = git(root, *apply_args, "--index", "--check", "-", stdin=diff, check=False)
    if r.returncode != 0:
        raise CarryError("the diff does not apply to HEAD: " + r.stderr.decode(errors="replace").strip())
    git(root, "checkout", "-q", "-b", branch)
    git(root, *apply_args, "--index", "-", stdin=diff)
    staged = git(root, "diff", "--cached", "--name-only", "--no-renames", "-z").stdout
    if set(staged.decode("utf-8").split("\0")) - {""} != expected:
        raise CarryError(f"staged paths differ from the manifest (branch {branch} left for review)")
    for f in files:
        path = project / f["path"]
        data = path.read_bytes() if path.is_file() and not path.is_symlink() else None
        indexed = git(root, "show", ":" + prefix + f["path"]).stdout
        if not matches_manifest(f, indexed, data):
            raise CarryError(f"{f['path']}: result differs from the manifest (branch {branch} left for review)")
    # Git must also consider the working representation consistent with the index.
    if git(root, "diff", "--quiet", "--", *sorted(expected), check=False).returncode != 0:
        raise CarryError(f"working files differ from the index (branch {branch} left for review)")
    git(root, "-c", "user.name=AIVERSE LivePatch", "-c", "user.email=livepatch@localhost", "commit", "-q",
        "-m", f"LivePatch carry-over {patch_id}\n\nAccepted live edit carried into the project (docs/livepatch.md).")
    sha = git(root, "rev-parse", "HEAD").stdout.decode().strip()
    result = {"patch_id": patch_id, "status": "applied", "commit_sha": sha, "build": "", "branch": branch}
    if build_cmd:
        argv = shlex.split(build_cmd) if isinstance(build_cmd, str) else list(build_cmd)
        rc = run(argv, cwd=project).returncode
        result["build_exit"] = rc
        if rc == 0:
            bid = build_id or f"{sha[:12]}-{int(time.time())}"
            if not target_id(bid):
                raise CarryError("invalid build id")
            result.update(status="carried_over", build=bid)
    return result


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--project", required=True)
    ap.add_argument("--patch-id", required=True)
    ap.add_argument("--bundle", help="bundle JSON (files, diff_base64); default: read from --store")
    ap.add_argument("--build-cmd")
    ap.add_argument("--build-id")
    ap.add_argument("--store", help="local bridge SQLite store (records the result)")
    ap.add_argument("--token", help="agent token for --store")
    a = ap.parse_args(argv)
    try:
        store = Store(a.store) if a.store else None
        if store and not a.token:
            raise CarryError("--store needs --token")
        if a.bundle:
            bundle = json.loads(pathlib.Path(a.bundle).read_text(encoding="utf-8"))
        elif store:
            bundle = store.get_project_patch(a.token, a.patch_id)
        else:
            raise CarryError("--bundle or --store is required")
        result = carry(a.project, a.patch_id, bundle, a.build_cmd, a.build_id)
        if store:
            store.mark_project_patch(a.token, a.patch_id, "applied", result["commit_sha"])
            if result["status"] == "carried_over":
                store.mark_project_patch(a.token, a.patch_id, "carried_over", result["commit_sha"], result["build"])
    except (CarryError, BridgeError, OSError, ValueError) as e:
        print(f"carry_over: {e}", file=sys.stderr)
        return 2
    print(json.dumps(result))
    return 0 if result["status"] == "carried_over" or not a.build_cmd else 1


if __name__ == "__main__":
    sys.exit(main())
