#!/usr/bin/env python3
"""Cloud build of an AIVERSE game on GitHub Actions in the game's own repository (docs/cloud-build.md).

The build runs on the repository owner's Actions minutes (free on public repositories) or on their own
runners; AIVERSE runs no servers. This tool talks to GitHub only through the GitHub CLI (`gh`), which keeps
the sign-in and encrypts secrets, and to the project's Git checkout through `git`.

  cloud_build.py check     --project P               what is ready: gh, sign-in, repository, workflow, secrets
  cloud_build.py setup     --project P [--engine-ref R] [--runners JSON] [--force]
                                                     write .github/workflows/aiverse-build.yml (no commit)
  cloud_build.py push      --project P [--message M] commit the workflow file only and push the branch
  cloud_build.py start     --project P --platforms a,b [--config Release] [--ref BRANCH] [--engine-ref R]
                           [--protect] [--testflight]   start a build; returns the run id
  cloud_build.py runs      --project P [--limit N]    recent cloud builds
  cloud_build.py status    --project P --run ID       per-platform progress, warnings, artifacts, minutes
  cloud_build.py cancel    --project P --run ID
  cloud_build.py download  --project P --run ID [--platforms a,b] [--out DIR]
                                                     artifacts into <project>/Builds/cloud/<run>/<platform>/
  cloud_build.py secrets   --project P                which signing secrets exist (names only, never values)
  cloud_build.py secret-set --project P --name N (--value-file F | --file F)
                                                     F with --value-file is read and deleted; --file is base64-encoded
  cloud_build.py android-keystore --project P --alias A --password-file F [--dname D]
                                                     new release keystore (kept in ~/.aiverse/keystores) + 4 secrets
  cloud_build.py login     [--token-file F]          gh sign-in (browser flow when no token file)
  cloud_build.py install-gh                          download the GitHub CLI into ~/.aiverse/toolchains/gh

Every command accepts --json: one JSON object {"ok": true, "result": ...} or {"ok": false, "error": ...}.
`gh` comes from $AIVERSE_GH, ~/.aiverse/toolchains/gh, or PATH.
"""
from __future__ import annotations

import argparse
import base64
import datetime as _dt
import io
import json
import os
import platform
import re
import shutil
import stat
import subprocess
import sys
import tarfile
import time
import urllib.request
import uuid
import zipfile
from pathlib import Path

WORKFLOW_FILE = os.environ.get('AIVERSE_CLOUD_WORKFLOW') or 'aiverse-build.yml'   # override: follow another caller (engine self-test)
WORKFLOW_PATH = '.github/workflows/' + WORKFLOW_FILE
ENGINE_REPOSITORY = 'chromealex/AIVERSE'
REUSABLE = '.github/workflows/game-build.yml'
PLATFORMS = ['windows', 'linux', 'android', 'macos', 'ios', 'web']
# job name suffix (game-build.yml "build <x>") -> platforms it produces
JOB_PLATFORMS = {'windows': ['windows'], 'linux': ['linux'], 'android': ['android'], 'apple': ['macos', 'ios'], 'web': ['web']}
ARTIFACT_OF = {'windows': 'aiverse-windows', 'linux': 'aiverse-linux', 'android': 'aiverse-android',
               'macos': 'aiverse-apple', 'ios': 'aiverse-apple', 'web': 'aiverse-web'}
# Signing secrets per platform (game-build.yml header). Values are never read back: GitHub returns names only.
SIGNING = {
    'android': {'required': ['ANDROID_KEYSTORE_BASE64', 'ANDROID_KEYSTORE_PASSWORD', 'ANDROID_KEY_ALIAS', 'ANDROID_KEY_PASSWORD'],
                'without': 'APK/AAB signed with the debug key: installs for testing, Google Play refuses it'},
    'ios': {'required': ['APPLE_TEAM_ID', 'ASC_KEY_ID', 'ASC_ISSUER_ID', 'ASC_KEY_P8_BASE64'],
            'without': 'iOS Simulator app and Xcode project only, no .ipa (needs an Apple Developer account, not a Mac)'},
    'macos': {'required': ['MACOS_CERT_P12_BASE64', 'MACOS_CERT_PASSWORD'], 'optional': ['ASC_KEY_ID', 'ASC_ISSUER_ID', 'ASC_KEY_P8_BASE64'],
              'without': 'ad-hoc signed .app: Gatekeeper asks players to confirm the first launch'},
    'windows': {'required': ['WINDOWS_CERT_PFX_BASE64', 'WINDOWS_CERT_PASSWORD'],
                'without': 'unsigned .exe: SmartScreen warns players'},
}
KNOWN_SECRETS = sorted({n for s in SIGNING.values() for n in s['required'] + s.get('optional', [])})
# GitHub bills a minute on these hosted runners at this multiple of a Linux minute (private repositories only).
MINUTE_MULTIPLIER = {'linux': 1, 'windows': 2, 'macos': 10}


class CloudError(RuntimeError):
    pass


# ---------------------------------------------------------------- pure helpers (unit-tested)

def parse_platforms(text) -> list[str]:
    items = text if isinstance(text, list) else re.split(r'[\s,]+', str(text or ''))
    raw = [p.strip().lower() for p in items if p and p.strip()]
    if not raw or 'all' in raw:
        return list(PLATFORMS)
    bad = [p for p in raw if p not in PLATFORMS]
    if bad:
        raise CloudError(f"unknown platform(s): {', '.join(bad)}; expected {', '.join(PLATFORMS)} or all")
    return [p for p in PLATFORMS if p in raw]


def parse_github_remote(url: str) -> str | None:
    """owner/repo of a github.com remote URL (https, ssh, git@), else None."""
    url = url.strip()
    m = re.match(r'^(?:https?://(?:[^@/]+@)?github\.com/|git@github\.com:|ssh://git@github\.com(?::\d+)?/)([^/\s]+)/([^/\s]+?)(?:\.git)?/?$', url)
    return f'{m.group(1)}/{m.group(2)}' if m else None


def render_stub(template: str, engine_ref: str, project_path: str, runners: str = '{}') -> str:
    if not re.fullmatch(r'[A-Za-z0-9._/-]+', engine_ref):
        raise CloudError(f'bad engine ref: {engine_ref}')
    project_path = (project_path or '.').replace('\\', '/')
    if '..' in project_path.split('/') or project_path.startswith('/') or not re.fullmatch(r'[A-Za-z0-9._/ -]+', project_path):
        raise CloudError(f'bad project path: {project_path}')
    try:
        parsed = json.loads(runners or '{}')
    except json.JSONDecodeError as e:
        raise CloudError(f'runners: {e}') from e
    if not isinstance(parsed, dict) or any(k not in PLATFORMS for k in parsed):
        raise CloudError('runners: a JSON object platform -> runs-on label or list')
    compact = json.dumps(parsed, separators=(', ', ': '))
    if "'" in compact:
        raise CloudError("runners: no single quotes")
    return (template.replace('__ENGINE_REF__', engine_ref)
            .replace('__PROJECT_PATH__', project_path if project_path != '' else '.')
            .replace('__RUNNERS__', compact))


def signing_status(names) -> dict:
    have = set(names)
    out = {}
    for plat, spec in SIGNING.items():
        missing = [n for n in spec['required'] if n not in have]
        out[plat] = {'signed': not missing, 'missing': missing, 'withoutSecrets': spec['without']}
        if plat == 'macos':
            out[plat]['notarized'] = not missing and all(n in have for n in spec['optional'])
    return out


def _parse_time(s):
    if not s:
        return None
    return _dt.datetime.strptime(s.replace('Z', '+0000'), '%Y-%m-%dT%H:%M:%S%z')


def runner_os(labels) -> str:
    text = ' '.join(labels or []).lower()
    if 'macos' in text or 'mac' in text:
        return 'macos'
    if 'windows' in text:
        return 'windows'
    return 'linux'


def summarize_jobs(jobs: list, requested=None) -> dict:
    """Per-platform state from the GitHub jobs list of a game-build.yml run."""
    requested = parse_platforms(requested) if requested else list(PLATFORMS)
    out = {p: {'state': 'queued' if p in requested else 'skipped', 'step': '', 'progress': 0.0, 'url': '', 'seconds': 0}
           for p in requested}
    plan = None
    minutes = {'linux': 0.0, 'windows': 0.0, 'macos': 0.0}
    for job in jobs:
        name = job.get('name', '')
        tail = name.rsplit('/', 1)[-1].strip()
        started, done = _parse_time(job.get('started_at')), _parse_time(job.get('completed_at'))
        seconds = int((done - started).total_seconds()) if started and done else 0
        if started and not done:   # running job: elapsed time so far (not counted as billed minutes yet)
            elapsed = int((_dt.datetime.now(_dt.timezone.utc) - started).total_seconds())
        else:
            elapsed = seconds
        if seconds > 0 and not job.get('labels', [None]) == ['self-hosted'] and 'self-hosted' not in (job.get('labels') or []):
            minutes[runner_os(job.get('labels'))] += seconds / 60.0
        if tail == 'plan':
            plan = job
            continue
        m = re.match(r'build (\w+)$', tail)
        if not m or m.group(1) not in JOB_PLATFORMS:
            continue
        steps = job.get('steps') or []
        finished = sum(1 for s in steps if s.get('status') == 'completed')
        current = next((s.get('name', '') for s in steps if s.get('status') == 'in_progress'), '')
        failed_step = next((s.get('name', '') for s in steps if s.get('conclusion') == 'failure'), '')   # where it broke
        for plat in JOB_PLATFORMS[m.group(1)]:
            if plat not in out:
                continue
            state = _job_state(job)
            if m.group(1) == 'apple':   # one Mac job builds both: its macOS / iOS steps carry each result
                key = 'macOS' if plat == 'macos' else 'iOS'
                step = next((s for s in steps if s.get('name', '').startswith(key)), None)
                if step and job.get('status') == 'completed':
                    state = _job_state(step) if step.get('conclusion') != 'skipped' else state
                    if job.get('conclusion') == 'failure' and step.get('conclusion') == 'success':
                        state = 'success'
            out[plat].update({'state': state, 'step': current or failed_step,
                              'progress': round(finished / len(steps), 3) if steps else 0.0,
                              'url': job.get('html_url', ''), 'seconds': max(elapsed, 0), 'jobId': job.get('id')})
    if plan and plan.get('conclusion') == 'failure':
        for p in out.values():
            if p['state'] == 'queued':
                p['state'] = 'failure'
                p['step'] = 'plan'
    billed = sum(MINUTE_MULTIPLIER[k] * v for k, v in minutes.items())
    return {'platforms': out, 'minutes': {k: round(v, 1) for k, v in minutes.items()}, 'billedMinutesIfPrivate': round(billed, 1)}


# GitHub runner housekeeping notes that say nothing about the game build (seen on every hosted job).
RUNNER_NOISE = re.compile(r'Node\.js \d+ is deprecated|is deprecated and will no longer receive updates|'
                          r'Failed to (restore|save)\b|No cached files found|Cache service responded with|Our services aren.t available right now', re.I)


def runner_noise(message: str) -> bool:
    return bool(RUNNER_NOISE.search(message or ''))


APPLE_NOTE = {'macos': re.compile(r'\bmacOS\b|Gatekeeper|notari', re.I), 'ios': re.compile(r'\biOS\b|\.ipa\b|Simulator|TestFlight|provisioning', re.I)}


def platform_notes(plat: str, state: str, notes: list) -> dict:
    """Warnings and errors of one platform from its job's annotations. The Mac job builds macOS and iOS: a
    warning that names the other one is not shown here, and job errors go only to a platform that did not succeed."""
    warnings, errors = set(), set()
    other = {'macos': 'ios', 'ios': 'macos'}.get(plat)
    for n in notes:
        msg = (n.get('message') or '').strip()
        if not msg or runner_noise(msg):
            continue
        level = n.get('annotation_level')
        if level == 'warning':
            if other and APPLE_NOTE[other].search(msg) and not APPLE_NOTE[plat].search(msg):
                continue
            warnings.add(msg)
        elif level == 'failure' and state != 'success':
            errors.add(msg)
    return {'warnings': sorted(warnings), 'errors': sorted(errors)[:5]}


def _job_state(job) -> str:
    status, conclusion = job.get('status'), job.get('conclusion')
    if status != 'completed':
        return 'running' if status == 'in_progress' else 'queued'
    return {'success': 'success', 'failure': 'failure', 'cancelled': 'cancelled', 'skipped': 'skipped',
            'timed_out': 'failure'}.get(conclusion or '', conclusion or 'unknown')


def requested_from_title(title: str) -> list[str] | None:
    m = re.match(r'AIVERSE build (\S+)', title or '')
    if not m:
        return None
    try:
        return parse_platforms(m.group(1))
    except CloudError:
        return None


# ---------------------------------------------------------------- processes

def gh_path() -> str | None:
    env = os.environ.get('AIVERSE_GH')
    if env:
        return env
    exe = 'gh.exe' if os.name == 'nt' else 'gh'
    local = Path.home() / '.aiverse' / 'toolchains' / 'gh' / 'bin' / exe
    if local.is_file():
        return str(local)
    found = shutil.which('gh')
    if found:
        return found
    for d in ('/opt/homebrew/bin', '/usr/local/bin', r'C:\Program Files\GitHub CLI'):
        if (Path(d) / exe).is_file():
            return str(Path(d) / exe)
    return None


def gh(args, *, input=None, check=True, parse=True):
    exe = gh_path()
    if not exe:
        raise CloudError('GitHub CLI (gh) not found: install it (cloud_build.py install-gh, brew install gh or winget install GitHub.cli)')
    env = dict(os.environ, GH_PROMPT_DISABLED='1', GH_NO_UPDATE_NOTIFIER='1', NO_COLOR='1')
    cmd = [sys.executable, exe, *args] if exe.lower().endswith('.py') else [exe, *args]   # AIVERSE_GH=<script>.py (tests)
    r = subprocess.run(cmd, input=input, stdin=None if input is not None else subprocess.DEVNULL,
                       capture_output=True, text=True, env=env)
    if check and r.returncode != 0:
        msg = (r.stderr or r.stdout).strip().splitlines()
        raise CloudError('gh ' + (args[0] if args else '') + ': ' + (msg[-1] if msg else f'exit {r.returncode}'))
    if not parse:
        return r
    out = r.stdout.strip()
    return json.loads(out) if out else None


def gh_api(path, method='GET', body=None, check=True):
    args = ['api', '-H', 'Accept: application/vnd.github+json', '-X', method, path]
    if body is not None:
        args += ['--input', '-']
    return gh(args, input=json.dumps(body) if body is not None else None, check=check)


def git(project, *args, check=True) -> str:
    r = subprocess.run(['git', '-C', str(project), *args], capture_output=True, text=True)
    if check and r.returncode != 0:
        raise CloudError('git ' + args[0] + ': ' + (r.stderr.strip().splitlines() or [f'exit {r.returncode}'])[-1])
    return r.stdout.strip() if r.returncode == 0 else ''


def engine_dir() -> Path:
    return Path(__file__).resolve().parents[2]


def engine_version() -> str:
    text = (engine_dir() / 'CMakeLists.txt').read_text(encoding='utf-8', errors='replace')
    m = re.search(r'project\(AIVERSE\s+VERSION\s+([0-9.]+)', text)
    return m.group(1) if m else ''


# ---------------------------------------------------------------- repository

def repo_info(project: str) -> dict:
    p = Path(project).resolve()
    if not (p / 'game.json').is_file():
        raise CloudError(f'not a game folder (no game.json): {p.name}')
    if not shutil.which('git'):
        raise CloudError('git not found')
    root = git(p, 'rev-parse', '--show-toplevel', check=False)
    info = {'git': bool(root)}
    if not root:
        return info
    root = Path(root).resolve()
    rel = os.path.relpath(p, root).replace('\\', '/')
    remote = git(root, 'remote', 'get-url', 'origin', check=False)
    branch = git(root, 'rev-parse', '--abbrev-ref', 'HEAD', check=False)
    dirty = [ln for ln in git(root, 'status', '--porcelain', check=False).splitlines() if ln and '/Builds/' not in ln and not ln[3:].startswith('Builds/')]
    upstream = git(root, 'rev-parse', '--abbrev-ref', '@{u}', check=False)
    ahead = behind = None
    if upstream:
        counts = git(root, 'rev-list', '--left-right', '--count', '@{u}...HEAD', check=False).split()
        if len(counts) == 2:
            behind, ahead = int(counts[0]), int(counts[1])
    info.update({'root': str(root), 'projectPath': '.' if rel == '.' else rel, 'remote': remote,
                 'repository': parse_github_remote(remote) if remote else None, 'branch': branch,
                 'head': git(root, 'rev-parse', 'HEAD', check=False), 'upstream': upstream or None,
                 'unpushedCommits': ahead, 'behind': behind, 'uncommittedFiles': len(dirty),
                 'workflowLocal': (root / WORKFLOW_PATH).is_file()})
    return info


def need_repo(project: str) -> dict:
    info = repo_info(project)
    if not info.get('git'):
        raise CloudError('the project is not in a Git repository: create one on GitHub and push the project first (docs/cloud-build.md)')
    if not info.get('repository'):
        raise CloudError('the Git remote "origin" is not a github.com repository')
    return info


# ---------------------------------------------------------------- commands

def cmd_check(a) -> dict:
    out = {'gh': None, 'login': None, 'repository': None, 'ready': False, 'problems': []}
    exe = gh_path()
    if exe:
        v = gh(['--version'], parse=False, check=False)
        out['gh'] = {'path': exe, 'version': (v.stdout.split() + ['', '', ''])[2]}
        st = gh(['api', 'user', '--jq', '{login: .login}'], check=False, parse=False)
        if st.returncode == 0:
            out['login'] = json.loads(st.stdout).get('login')
        else:
            out['problems'].append('not signed in to GitHub (login)')
    else:
        out['problems'].append('GitHub CLI (gh) is not installed (install-gh)')
    info = repo_info(a.project)
    out['git'] = info
    if not info.get('git'):
        out['problems'].append('the project is not in a Git repository')
    elif not info.get('repository'):
        out['problems'].append('no github.com remote "origin"')
    if out['login'] and info.get('repository'):
        repo = gh_api(f"repos/{info['repository']}", check=False)
        if repo is None or 'full_name' not in (repo or {}):
            out['problems'].append(f"repository {info['repository']} is not reachable with this sign-in")
        else:
            default = repo.get('default_branch', 'main')
            out['repository'] = {'name': repo['full_name'], 'private': repo.get('private', False), 'defaultBranch': default,
                                 'url': repo.get('html_url', ''), 'actionsMinutesNote':
                                 'private: minutes come from the owner\'s monthly quota (macOS x10, Windows x2)' if repo.get('private')
                                 else 'public: standard GitHub-hosted runners are free'}
            on_default = gh(['api', f"repos/{info['repository']}/contents/{WORKFLOW_PATH}?ref={default}", '--jq', '.sha'], check=False, parse=False)
            out['workflowOnDefaultBranch'] = on_default.returncode == 0
            if not out['workflowOnDefaultBranch']:
                out['problems'].append(f'{WORKFLOW_PATH} is not on the default branch {default} yet (setup, then push)')
            names = [s['name'] for s in (gh_api(f"repos/{info['repository']}/actions/secrets?per_page=100", check=False) or {}).get('secrets', [])]
            out['signing'] = signing_status(names)
    if info.get('git') and info.get('repository') and info.get('unpushedCommits'):
        out['problems'].append(f"{info['unpushedCommits']} commit(s) are not pushed: the cloud builds the pushed state")
    if info.get('git') and info.get('uncommittedFiles'):
        out['warnings'] = [f"{info['uncommittedFiles']} uncommitted change(s) will not be in the cloud build"]
    out['ready'] = not out['problems']
    return out


def default_engine_ref() -> str:
    """The newest engine ref that has game-build.yml: v<this engine version> when that tag has it, else main."""
    v = engine_version()
    if v and gh_path():
        r = gh(['api', f'repos/{ENGINE_REPOSITORY}/contents/{REUSABLE}?ref=v{v}', '--jq', '.sha'], check=False, parse=False)
        if r.returncode == 0:
            return 'v' + v
    return 'main'


def cmd_setup(a) -> dict:
    info = need_repo(a.project)
    target = Path(info['root']) / WORKFLOW_PATH
    if target.exists() and not a.force:
        return {'written': False, 'path': WORKFLOW_PATH, 'reason': 'already exists (force to replace)', 'git': info}
    template = (engine_dir() / 'platform' / 'cloud-build' / WORKFLOW_FILE).read_text(encoding='utf-8')
    ref = a.engine_ref or default_engine_ref()
    text = render_stub(template, ref, info['projectPath'], a.runners or '{}')
    target.parent.mkdir(parents=True, exist_ok=True)
    target.write_text(text, encoding='utf-8', newline='\n')
    ignore = Path(info['root']) / '.gitignore'
    builds = (info['projectPath'].rstrip('/') + '/Builds/') if info['projectPath'] != '.' else 'Builds/'
    lines = ignore.read_text(encoding='utf-8').splitlines() if ignore.exists() else []
    if builds not in lines and '/' + builds not in lines:
        with ignore.open('a', encoding='utf-8', newline='\n') as f:
            f.write(('' if not lines or lines[-1] == '' else '\n') + builds + '\n')
    return {'written': True, 'path': WORKFLOW_PATH, 'engineRef': ref, 'projectPath': info['projectPath'],
            'next': 'commit and push it (push), then start a build'}


def cmd_push(a) -> dict:
    info = need_repo(a.project)
    root = info['root']
    if not (Path(root) / WORKFLOW_PATH).is_file():
        raise CloudError('no workflow file yet: run setup first')
    git(root, 'add', '--', WORKFLOW_PATH, '.gitignore')
    staged = git(root, 'diff', '--cached', '--name-only').splitlines()
    extra = [f for f in staged if f not in (WORKFLOW_PATH, '.gitignore')]
    if extra:
        raise CloudError('other files are staged (' + ', '.join(extra[:5]) + '): commit them yourself first')
    if staged:
        git(root, 'commit', '-m', a.message or 'Add AIVERSE cloud build workflow', '--', WORKFLOW_PATH, '.gitignore')
    args = ['push'] + ([] if info.get('upstream') else ['-u', 'origin', info['branch']])
    r = subprocess.run(['git', '-C', root, *args], capture_output=True, text=True)
    if r.returncode != 0:
        raise CloudError('git push: ' + (r.stderr.strip().splitlines() or ['failed'])[-1])
    return {'committed': bool(staged), 'pushed': True, 'branch': info['branch']}


def find_run(repo: str, request_id: str, tries=12, delay=1.5):
    for _ in range(tries):
        runs = gh_api(f'repos/{repo}/actions/workflows/{WORKFLOW_FILE}/runs?event=workflow_dispatch&per_page=15') or {}
        for run in runs.get('workflow_runs', []):
            if request_id in (run.get('display_title') or '') or request_id in (run.get('name') or ''):
                return run
        time.sleep(delay)
    return None


def cmd_start(a) -> dict:
    info = need_repo(a.project)
    repo = info['repository']
    plats = parse_platforms(a.platforms)
    if a.config not in ('Release', 'Debug'):
        raise CloudError('config must be Release or Debug')
    if a.protect and a.config != 'Release':
        raise CloudError('protected builds are Release-only')
    ref = a.ref or info.get('branch') or 'main'
    if not a.ref and info.get('unpushedCommits'):
        raise CloudError(f"{info['unpushedCommits']} commit(s) on {ref} are not pushed: push them, or pass ref")
    request_id = 'studio-' + uuid.uuid4().hex[:10]
    inputs = {'platforms': ','.join(plats), 'config': a.config, 'engine-ref': a.engine_ref or '',
              'protect': 'true' if a.protect else 'false', 'testflight': 'true' if a.testflight else 'false',
              'request-id': request_id}
    r = gh(['api', '-X', 'POST', f'repos/{repo}/actions/workflows/{WORKFLOW_FILE}/dispatches', '--input', '-'],
           input=json.dumps({'ref': ref, 'inputs': inputs}), check=False, parse=False)
    if r.returncode != 0:
        msg = (r.stderr or r.stdout).strip()
        if '404' in msg:
            raise CloudError(f'{WORKFLOW_PATH} is not on the default branch of {repo}: run setup and push first')
        raise CloudError('dispatch: ' + (msg.splitlines() or ['failed'])[-1])
    run = find_run(repo, request_id)
    return {'requestId': request_id, 'repository': repo, 'ref': ref, 'platforms': plats, 'config': a.config,
            'runId': run.get('id') if run else None, 'url': run.get('html_url') if run else f'https://github.com/{repo}/actions',
            'note': None if run else 'started; the run is not listed yet: call runs in a few seconds'}


def run_brief(run) -> dict:
    return {'runId': run.get('id'), 'title': run.get('display_title'), 'status': run.get('status'), 'conclusion': run.get('conclusion'),
            'event': run.get('event'), 'branch': run.get('head_branch'), 'sha': (run.get('head_sha') or '')[:12],
            'created': run.get('created_at'), 'updated': run.get('updated_at'), 'url': run.get('html_url'),
            'platforms': requested_from_title(run.get('display_title'))}


def cmd_runs(a) -> dict:
    repo = need_repo(a.project)['repository']
    runs = gh_api(f'repos/{repo}/actions/workflows/{WORKFLOW_FILE}/runs?per_page={max(1, min(a.limit, 50))}', check=False) or {}
    return {'repository': repo, 'runs': [run_brief(r) for r in runs.get('workflow_runs', [])]}


def cmd_status(a) -> dict:
    repo = need_repo(a.project)['repository']
    run = gh_api(f'repos/{repo}/actions/runs/{int(a.run)}')
    jobs = []
    page = 1
    while True:
        chunk = gh_api(f'repos/{repo}/actions/runs/{int(a.run)}/jobs?per_page=100&page={page}') or {}
        jobs += chunk.get('jobs', [])
        if len(chunk.get('jobs', [])) < 100:
            break
        page += 1
    summary = summarize_jobs(jobs, requested_from_title(run.get('display_title')))
    cache: dict = {}
    for plat, st in summary['platforms'].items():   # ::warning:: lines (unsigned, debug key, ...) of finished jobs
        if st.get('jobId') and st['state'] in ('success', 'failure', 'cancelled'):
            if st['jobId'] not in cache:
                cache[st['jobId']] = gh_api(f"repos/{repo}/check-runs/{st['jobId']}/annotations", check=False) or []
            st.update(platform_notes(plat, st['state'], cache[st['jobId']]))
    arts = gh_api(f'repos/{repo}/actions/runs/{int(a.run)}/artifacts?per_page=100', check=False) or {}
    artifacts = [{'name': x['name'], 'bytes': x.get('size_in_bytes', 0), 'expired': x.get('expired', False), 'id': x['id']}
                 for x in arts.get('artifacts', [])]
    out = run_brief(run)
    out.update(summary)
    out['artifacts'] = artifacts
    out['downloaded'] = (Path(a.project) / 'Builds' / 'cloud' / str(int(a.run))).is_dir()
    return out


def cmd_cancel(a) -> dict:
    repo = need_repo(a.project)['repository']
    gh(['api', '-X', 'POST', f'repos/{repo}/actions/runs/{int(a.run)}/cancel'], parse=False)
    return {'cancelled': True, 'runId': int(a.run)}


def cmd_download(a) -> dict:
    repo = need_repo(a.project)['repository']
    plats = parse_platforms(a.platforms) if a.platforms else None
    names = sorted({ARTIFACT_OF[p] for p in plats}) if plats else None
    out = Path(a.out) if a.out else Path(a.project) / 'Builds' / 'cloud' / str(int(a.run))
    out.mkdir(parents=True, exist_ok=True)
    arts = (gh_api(f'repos/{repo}/actions/runs/{int(a.run)}/artifacts?per_page=100') or {}).get('artifacts', [])
    wanted = [x for x in arts if not x.get('expired') and (names is None or x['name'] in names or x['name'].startswith('aiverse-protected-keys'))]
    if not wanted:
        raise CloudError('no artifacts to download (the run has not finished, failed, or they expired)')
    files = {}
    for x in wanted:
        print(f"downloading {x['name']} ({x.get('size_in_bytes', 0) / 1048576:.1f} MB)", file=sys.stderr, flush=True)
        name = x['name']
        folder = 'protected-keys' if name.startswith('aiverse-protected-keys') else name.removeprefix('aiverse-')
        dest = out / folder
        if dest.exists():
            shutil.rmtree(dest)
        gh(['run', 'download', str(int(a.run)), '-R', repo, '-n', name, '-D', str(dest)], parse=False)
        files[folder] = sorted(str(p.relative_to(out)).replace('\\', '/') for p in dest.rglob('*') if p.is_file())
    result = {'dir': str(out), 'files': files}
    if 'protected-keys' in files:
        result['warning'] = 'protected-keys: upload these grant files to your key server; never ship or publish them'
    return result


def cmd_secrets(a) -> dict:
    repo = need_repo(a.project)['repository']
    names = [s['name'] for s in (gh_api(f'repos/{repo}/actions/secrets?per_page=100') or {}).get('secrets', [])]
    return {'repository': repo, 'names': sorted(n for n in names if n in KNOWN_SECRETS), 'signing': signing_status(names),
            'known': KNOWN_SECRETS}


def set_secret(repo: str, name: str, value: str):
    if name not in KNOWN_SECRETS:
        raise CloudError(f'unknown secret {name}; expected one of {", ".join(KNOWN_SECRETS)}')
    if not value:
        raise CloudError(f'{name}: empty value')
    gh(['secret', 'set', name, '-R', repo, '--app', 'actions'], input=value, parse=False)


def read_and_delete(path: str) -> str:
    p = Path(path)
    try:
        return p.read_text(encoding='utf-8').rstrip('\r\n')
    finally:
        try:
            p.unlink()
        except OSError:
            pass


def cmd_secret_set(a) -> dict:
    repo = need_repo(a.project)['repository']
    if bool(a.value_file) == bool(a.file):
        raise CloudError('give exactly one of value_file / file')
    value = read_and_delete(a.value_file) if a.value_file else base64.b64encode(Path(a.file).read_bytes()).decode()
    set_secret(repo, a.name, value)
    return {'set': a.name, 'repository': repo}


def find_keytool() -> str | None:
    exe = 'keytool.exe' if os.name == 'nt' else 'keytool'
    cands = []
    if os.environ.get('JAVA_HOME'):
        cands.append(Path(os.environ['JAVA_HOME']) / 'bin' / exe)
    tc = Path.home() / '.aiverse' / 'toolchains'
    if tc.is_dir():
        for d in sorted(tc.glob('jdk*')) + sorted(tc.glob('*/jdk*')):
            cands += [d / 'bin' / exe, d / 'Contents' / 'Home' / 'bin' / exe]
    for c in cands:
        if c.is_file():
            return str(c)
    return shutil.which('keytool')


def cmd_android_keystore(a) -> dict:
    repo = need_repo(a.project)['repository']
    password = read_and_delete(a.password_file)
    if len(password) < 6:
        raise CloudError('keystore password: at least 6 characters')
    if not re.fullmatch(r'[A-Za-z0-9_.-]{1,64}', a.alias):
        raise CloudError('alias: letters, digits, _ . - only')
    keytool = find_keytool()
    if not keytool:
        raise CloudError('keytool not found: install JDK 17 (toolchain_install jdk)')
    store = Path.home() / '.aiverse' / 'keystores'
    store.mkdir(parents=True, exist_ok=True)
    path = store / (repo.replace('/', '-') + '-' + a.alias + '.jks')
    if path.exists():
        raise CloudError(f'{path.name} already exists in ~/.aiverse/keystores: use it (secret-set --file) or pick another alias')
    env = dict(os.environ, AIVERSE_KS_PASS=password)
    r = subprocess.run([keytool, '-genkeypair', '-keystore', str(path), '-alias', a.alias, '-keyalg', 'RSA', '-keysize', '2048',
                        '-validity', '10000', '-storetype', 'JKS', '-storepass:env', 'AIVERSE_KS_PASS', '-keypass:env', 'AIVERSE_KS_PASS',
                        '-dname', a.dname or 'CN=AIVERSE game'], capture_output=True, text=True, env=env)
    if r.returncode != 0:
        raise CloudError('keytool: ' + (r.stderr.strip().splitlines() or ['failed'])[-1])
    try:
        os.chmod(path, stat.S_IRUSR | stat.S_IWUSR)
    except OSError:
        pass
    set_secret(repo, 'ANDROID_KEYSTORE_BASE64', base64.b64encode(path.read_bytes()).decode())
    set_secret(repo, 'ANDROID_KEYSTORE_PASSWORD', password)
    set_secret(repo, 'ANDROID_KEY_ALIAS', a.alias)
    set_secret(repo, 'ANDROID_KEY_PASSWORD', password)
    return {'keystore': '~/.aiverse/keystores/' + path.name, 'alias': a.alias, 'secrets': SIGNING['android']['required'],
            'warning': 'back up this keystore and its password: Google Play accepts updates only signed with the same key'}


def cmd_login(a) -> dict:
    if a.token_file:
        token = read_and_delete(a.token_file)
        gh(['auth', 'login', '--hostname', 'github.com', '--git-protocol', 'https', '--with-token'], input=token + '\n', parse=False)
    else:
        exe = gh_path()
        if not exe:
            raise CloudError('GitHub CLI (gh) not found (install-gh)')
        # Browser flow: gh prints a one-time code and opens github.com/login/device; stdin is not a terminal, so
        # its "press Enter" prompt continues at once. Run it in the background (the log shows the code).
        r = subprocess.run([exe, 'auth', 'login', '--hostname', 'github.com', '--git-protocol', 'https', '--web', '--scopes', 'workflow'],
                           stdin=subprocess.DEVNULL, stdout=sys.stderr, stderr=sys.stderr, text=True)
        if r.returncode != 0:
            raise CloudError('gh auth login failed')
    who = gh(['api', 'user', '--jq', '{login: .login}'])
    return {'login': who.get('login')}


def cmd_install_gh(a) -> dict:
    system, machine = platform.system(), platform.machine().lower()
    arch = 'arm64' if machine in ('arm64', 'aarch64') else 'amd64'
    if system == 'Darwin':
        pattern = r'gh_[\d.]+_macOS_universal\.zip$'
    elif system == 'Windows':
        pattern = rf'gh_[\d.]+_windows_{arch}\.zip$'
    else:
        pattern = rf'gh_[\d.]+_linux_{arch}\.tar\.gz$'
    with urllib.request.urlopen('https://api.github.com/repos/cli/cli/releases/latest', timeout=30) as r:
        release = json.load(r)
    asset = next((x for x in release.get('assets', []) if re.search(pattern, x['name'])), None)
    if not asset:
        raise CloudError(f'no GitHub CLI download for {system} {arch}')
    print(f"downloading {asset['name']}", file=sys.stderr, flush=True)
    with urllib.request.urlopen(asset['browser_download_url'], timeout=300) as r:
        data = r.read()
    dest = Path.home() / '.aiverse' / 'toolchains' / 'gh'
    if dest.exists():
        shutil.rmtree(dest)
    (dest / 'bin').mkdir(parents=True)
    exe = 'gh.exe' if system == 'Windows' else 'gh'
    if asset['name'].endswith('.zip'):
        with zipfile.ZipFile(io.BytesIO(data)) as z:
            member = next(n for n in z.namelist() if n.endswith('/bin/' + exe) or n == 'bin/' + exe)
            (dest / 'bin' / exe).write_bytes(z.read(member))
    else:
        with tarfile.open(fileobj=io.BytesIO(data), mode='r:gz') as t:
            member = next(m for m in t.getmembers() if m.name.endswith('/bin/gh'))
            (dest / 'bin' / exe).write_bytes(t.extractfile(member).read())
    os.chmod(dest / 'bin' / exe, 0o755)
    return {'installed': release.get('tag_name'), 'path': '~/.aiverse/toolchains/gh/bin/' + exe}


COMMANDS = {
    'check': cmd_check, 'setup': cmd_setup, 'push': cmd_push, 'start': cmd_start, 'runs': cmd_runs, 'status': cmd_status,
    'cancel': cmd_cancel, 'download': cmd_download, 'secrets': cmd_secrets, 'secret-set': cmd_secret_set,
    'android-keystore': cmd_android_keystore, 'login': cmd_login, 'install-gh': cmd_install_gh,
}


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument('--json', action='store_true')
    sub = ap.add_subparsers(dest='cmd', required=True)
    for name in COMMANDS:
        s = sub.add_parser(name)
        s.add_argument('--json', action='store_true', default=argparse.SUPPRESS)
        if name not in ('login', 'install-gh'):
            s.add_argument('--project', required=True)
        if name == 'setup':
            s.add_argument('--engine-ref', default='')
            s.add_argument('--runners', default='{}')
            s.add_argument('--force', action='store_true')
        if name == 'push':
            s.add_argument('--message', default='')
        if name == 'start':
            s.add_argument('--platforms', default='all')
            s.add_argument('--config', default='Release')
            s.add_argument('--ref', default='')
            s.add_argument('--engine-ref', default='')
            s.add_argument('--protect', action='store_true')
            s.add_argument('--testflight', action='store_true')
        if name == 'runs':
            s.add_argument('--limit', type=int, default=10)
        if name in ('status', 'cancel', 'download'):
            s.add_argument('--run', required=True, type=int)
        if name == 'download':
            s.add_argument('--platforms', default='')
            s.add_argument('--out', default='')
        if name == 'secret-set':
            s.add_argument('--name', required=True)
            s.add_argument('--value-file', default='')
            s.add_argument('--file', default='')
        if name == 'android-keystore':
            s.add_argument('--alias', required=True)
            s.add_argument('--password-file', required=True)
            s.add_argument('--dname', default='')
        if name == 'login':
            s.add_argument('--token-file', default='')
    a = ap.parse_args(argv)
    try:
        result = COMMANDS[a.cmd](a)
    except (CloudError, OSError, json.JSONDecodeError) as e:
        if getattr(a, 'json', False):
            print(json.dumps({'ok': False, 'error': str(e)}, ensure_ascii=False))
        else:
            print('error: ' + str(e), file=sys.stderr)
        return 1
    if getattr(a, 'json', False):
        print(json.dumps({'ok': True, 'result': result}, ensure_ascii=False, indent=2))
    else:
        print(json.dumps(result, ensure_ascii=False, indent=2))
    return 0


if __name__ == '__main__':
    sys.exit(main())
