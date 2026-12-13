#!/usr/bin/env python3
"""Publish a package folder to the package catalog (AIVERSE-PACKAGES) as a pull request.

Made for modeling asset packs (MCP modeling_pack_export writes Builds/packages/models/<id>/ of a project;
docs/modeling-packages.md) but works for any catalog package folder (aiverse.package.json, README.md, previews,
files/). Publication is a deliberate, user-confirmed step:

  publish_package.py --package <dir> --plan          summary + confirmation token, changes nothing
  publish_package.py --package <dir> --confirm <t>   clone the catalog, copy the package to <category>/<id>/,
                                                     run the catalog's own tools/catalog.py check, commit on
                                                     branch pack/<id>-<version>, push and open the pull request
  --dry-run                                          the same without push and pull request (local commit only)

The token is a digest of every file of the package folder, so a confirmation covers exactly the files the user
saw; any change after the summary needs a new confirmation. The catalog owner accepts the pull request with the
label `accept` (CONTRIBUTING.md of the catalog): files/ becomes the release archive and never enters main.
Pushing goes to the catalog itself when the signed-in GitHub account owns it, else to the account's fork.
Needs git and the gh CLI (signed in) for push and pull request. Standard library only.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

DEFAULT_REPO = 'chromealex/AIVERSE-PACKAGES'
MANIFEST = 'aiverse.package.json'
ID_RE = re.compile(r'^[a-z0-9][a-z0-9-]{1,62}$')
VERSION_RE = re.compile(r'^\d+\.\d+\.\d+$')
REPO_RE = re.compile(r'^[A-Za-z0-9_.-]+/[A-Za-z0-9_.-]+$')
MAX_FILE = 100 * 1024 * 1024      # one file in a git push (the catalog's own limit)
MAX_TOTAL = 2000 * 1024 * 1024    # files/ of one pull request


class PublishError(Exception):
    pass


def package_files(folder: Path) -> list[Path]:
    out = []
    for p in sorted(folder.rglob('*')):
        if p.is_symlink():
            raise PublishError(f'symbolic link in the package: {p.relative_to(folder).as_posix()}')
        if p.is_file():
            out.append(p)
    return out


def read_manifest(folder: Path) -> dict:
    path = folder / MANIFEST
    if not path.is_file():
        raise PublishError(f'{MANIFEST} not found in the package folder')
    m = json.loads(path.read_text(encoding='utf-8'))
    if not isinstance(m, dict):
        raise PublishError(f'{MANIFEST} is not a JSON object')
    if not ID_RE.match(str(m.get('id', ''))):
        raise PublishError('bad package id')
    if not VERSION_RE.match(str(m.get('version', ''))):
        raise PublishError('version must be MAJOR.MINOR.PATCH')
    if not re.match(r'^[a-z]+$', str(m.get('category', ''))):
        raise PublishError('bad category')
    if m.get('official'):
        raise PublishError('"official" packages are published by the catalog owner by hand, not from here')
    return m


def plan(folder: Path, repo: str) -> dict:
    if not REPO_RE.match(repo):
        raise PublishError('repo must be owner/name')
    folder = folder.resolve()
    m = read_manifest(folder)
    files, digest, total = [], hashlib.sha256(), 0
    for p in package_files(folder):
        rel = p.relative_to(folder).as_posix()
        if rel == 'versions.json':
            raise PublishError('versions.json is written by the catalog, remove it from the package')
        data = p.read_bytes()
        if len(data) > MAX_FILE:
            raise PublishError(f'{rel} is larger than 100 MB: host it as an archive (tools/catalog.py upload)')
        total += len(data)
        sha = hashlib.sha256(data).hexdigest()
        digest.update(f'{rel}\0{sha}\0'.encode())
        files.append({'path': rel, 'bytes': len(data)})
    if total > MAX_TOTAL:
        raise PublishError('package is larger than 2000 MB')
    if not any(f['path'] == 'README.md' for f in files):
        raise PublishError('README.md is required')
    digest.update(f"{repo}\0{m['category']}/{m['id']}\0".encode())
    return {
        'repo': repo,
        'id': m['id'],
        'version': m['version'],
        'title': m.get('title', ''),
        'license': m.get('license', ''),
        'target': f"{m['category']}/{m['id']}",
        'branch': f"pack/{m['id']}-{m['version']}",
        'files': files,
        'count': len(files),
        'bytes': total,
        'confirm': digest.hexdigest()[:16],
        'needsConfirmation': True,
        'note': 'Show this summary to the user. Publish only after the user explicitly agrees: '
                'call again with confirm set to this token.',
    }


def run(cmd: list[str], cwd: Path | None = None, check: bool = True) -> subprocess.CompletedProcess:
    r = subprocess.run(cmd, cwd=cwd, capture_output=True, text=True)
    if check and r.returncode != 0:
        tail = (r.stderr or r.stdout).strip().splitlines()[-12:]
        raise PublishError(f'{cmd[0]} {cmd[1] if len(cmd) > 1 else ""} failed: ' + ' | '.join(tail))
    return r


def gh_json(*args: str):
    r = run(['gh', 'api', *args])
    return json.loads(r.stdout) if r.stdout.strip() else None


def publish(folder: Path, repo: str, confirm: str, dry_run: bool, remote_url: str | None, work: Path | None,
            push_remote: str | None) -> dict:
    info = plan(folder, repo)
    if confirm != info['confirm']:
        raise PublishError('confirmation token does not match the package as it is now: '
                           'run --plan again, show the summary and ask the user')
    folder = folder.resolve()
    owner = repo.split('/')[0]
    login = None
    head_owner = owner
    if not dry_run and not push_remote:
        login = (gh_json('user') or {}).get('login')
        if not login:
            raise PublishError('gh is not signed in (gh auth login)')
        if login.lower() != owner.lower():
            gh_json('-X', 'POST', f'repos/{repo}/forks')   # idempotent: returns the existing fork
            head_owner = login
    tmp = Path(tempfile.mkdtemp(prefix='aiverse-publish-')) if work is None else work
    try:
        checkout = tmp / 'catalog'
        url = remote_url or f'https://github.com/{repo}.git'
        run(['git', 'clone', '--depth', '1', '--quiet', url, str(checkout)])
        target = checkout / info['target']
        known = target / 'versions.json'
        if known.is_file():
            published = (json.loads(known.read_text(encoding='utf-8')) or {}).get('versions', {})
            if info['version'] in published:
                raise PublishError(f"{info['id']} {info['version']} is already published: raise the version")
        if target.exists():
            for p in target.iterdir():   # keep the catalog's versions.json; the rest is replaced
                if p.name == 'versions.json':
                    continue
                shutil.rmtree(p) if p.is_dir() else p.unlink()
        target.mkdir(parents=True, exist_ok=True)
        for p in package_files(folder):
            dst = target / p.relative_to(folder)
            dst.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(p, dst)
        check = checkout / 'tools' / 'catalog.py'
        check_output = ''
        if check.is_file():
            r = run([sys.executable, '-I', str(check), 'check'], cwd=checkout, check=False)
            check_output = (r.stdout + r.stderr).strip()
            if r.returncode != 0:
                raise PublishError('catalog check failed: ' + ' | '.join(check_output.splitlines()[-15:]))
        branch = info['branch']
        run(['git', 'checkout', '-q', '-b', branch], cwd=checkout)
        run(['git', 'add', '-A', info['target']], cwd=checkout)
        title = f"{info['id']} {info['version']}: {info['title']}".strip()
        run(['git', '-c', 'user.name=AIVERSE modeling', '-c', 'user.email=modeling@users.noreply.github.com',
             'commit', '-q', '-m', title], cwd=checkout)
        commit = run(['git', 'rev-parse', 'HEAD'], cwd=checkout).stdout.strip()
        result = {'id': info['id'], 'version': info['version'], 'target': info['target'], 'branch': branch,
                  'commit': commit, 'check': check_output.splitlines()[-1] if check_output else 'no catalog check found',
                  'pushed': False}
        if dry_run:
            result['dryRun'] = True
            return result
        dest = push_remote or f'https://github.com/{head_owner}/{repo.split("/")[1]}.git'
        run(['git', '-c', 'credential.helper=', '-c', 'credential.helper=!gh auth git-credential',
             'push', '-q', dest, f'HEAD:refs/heads/{branch}'], cwd=checkout)
        result['pushed'] = True
        if push_remote:
            return result
        body = (f"Asset pack **{info['title']}** `{info['id']}` {info['version']} ({info['count']} files, "
                f"{info['bytes'] // 1024} KB), licence {info['license']}.\n\n"
                "Exported from the AIVERSE modeling library (modeling_pack_export) and published after the author "
                "confirmed it. `tools/catalog.py check` passed before the push. Accept with the label `accept`: "
                "files/ becomes the release archive and does not enter main.")
        pr = gh_json('-X', 'POST', f'repos/{repo}/pulls', '-f', f'title={title}', '-f', f'head={head_owner}:{branch}',
                     '-f', 'base=main', '-f', f'body={body}')
        result['pullRequest'] = (pr or {}).get('html_url', '')
        return result
    finally:
        if work is None:
            shutil.rmtree(tmp, ignore_errors=True)


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--package', required=True, help='package folder (aiverse.package.json at its root)')
    ap.add_argument('--repo', default=DEFAULT_REPO, help='catalog repository owner/name')
    mode = ap.add_mutually_exclusive_group(required=True)
    mode.add_argument('--plan', action='store_true', help='summary and confirmation token only')
    mode.add_argument('--confirm', help='token from --plan, after the user agreed')
    ap.add_argument('--dry-run', action='store_true', help='clone, check and commit locally; no push, no pull request')
    ap.add_argument('--remote-url', help=argparse.SUPPRESS)    # tests: clone from a local repository
    ap.add_argument('--push-remote', help=argparse.SUPPRESS)   # tests: push there, no pull request
    ap.add_argument('--work', help=argparse.SUPPRESS)          # tests: keep the checkout here
    ap.add_argument('--json', action='store_true', help='machine-readable output')
    a = ap.parse_args(argv)
    try:
        folder = Path(a.package)
        if a.plan:
            r = plan(folder, a.repo)
        else:
            r = publish(folder, a.repo, a.confirm, a.dry_run, a.remote_url, Path(a.work) if a.work else None,
                        a.push_remote)
    except (PublishError, OSError, ValueError) as e:
        if a.json:
            print(json.dumps({'ok': False, 'error': str(e)}, ensure_ascii=False))
        else:
            print(f'error: {e}', file=sys.stderr)
        return 1
    if a.json:
        print(json.dumps({'ok': True, 'result': r}, indent=2, ensure_ascii=False))
    else:
        print(json.dumps(r, indent=2, ensure_ascii=False))
    return 0


if __name__ == '__main__':
    sys.exit(main())
