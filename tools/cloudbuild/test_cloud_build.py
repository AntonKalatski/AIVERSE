#!/usr/bin/env python3
"""Tests of tools/cloudbuild/cloud_build.py without the network: a fake `gh` (AIVERSE_GH) answers from
recorded GitHub REST shapes and logs every call; real `git` repositories in a temp folder."""
from __future__ import annotations

import json
import os
import subprocess
import sys
import tempfile
import textwrap
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import cloud_build as cb  # noqa: E402

FAKE_GH = r'''#!/usr/bin/env python3
import json, os, sys
state = os.environ["FAKE_GH_STATE"]
args = sys.argv[1:]
stdin = "" if sys.stdin.isatty() else sys.stdin.read()
with open(os.path.join(state, "calls.jsonl"), "a") as f:
    f.write(json.dumps({"args": args, "stdin": stdin}) + "\n")
fx = json.load(open(os.path.join(state, "fixtures.json")))
if args[:1] == ["--version"]:
    print("gh version 2.89.0 (2026-03-26)"); sys.exit(0)
if args[:1] == ["secret"] or args[:2] == ["run", "download"]:
    if args[:2] == ["run", "download"]:
        d = args[args.index("-D") + 1]; os.makedirs(d, exist_ok=True)
        open(os.path.join(d, args[args.index("-n") + 1] + ".zip"), "w").write("x")
    sys.exit(0)
path = next((a for a in args if a.startswith("repos/") or a == "user"), "")
method = args[args.index("-X") + 1] if "-X" in args else "GET"
key = method + " " + path.split("?")[0]
if key not in fx:
    sys.stderr.write("HTTP 404: Not Found (" + key + ")\n"); sys.exit(1)
out = fx[key]
if "--jq" in args:
    out = {"login": out.get("login")} if path == "user" else out.get("sha")
print(json.dumps(out) if not isinstance(out, str) else out)
'''

REPO = 'octo/space-game'


def jobs_fixture():
    t0, t1 = '2026-12-12T10:00:00Z', '2026-12-12T10:20:00Z'
    step = lambda n, s='completed', c='success': {'name': n, 'status': s, 'conclusion': c}
    return [
        {'id': 1, 'name': 'build / plan', 'status': 'completed', 'conclusion': 'success', 'labels': ['ubuntu-24.04'],
         'started_at': t0, 'completed_at': '2026-12-12T10:01:00Z', 'steps': [step('Platforms')]},
        {'id': 2, 'name': 'build / build android', 'status': 'completed', 'conclusion': 'success', 'labels': ['ubuntu-24.04'],
         'started_at': t0, 'completed_at': t1, 'html_url': 'https://github.com/x/2', 'steps': [step('Package'), step('Upload')]},
        {'id': 3, 'name': 'build / build apple', 'status': 'completed', 'conclusion': 'failure', 'labels': ['macos-15'],
         'started_at': t0, 'completed_at': t1, 'steps': [step('Tools'), step('macOS .app (sign)'), step('iOS (.ipa)', c='failure')]},
        {'id': 4, 'name': 'build / build web', 'status': 'in_progress', 'conclusion': None, 'labels': ['ubuntu-24.04'],
         'started_at': t0, 'steps': [step('Package'), step('Smoke test', 'in_progress', None), step('Upload', 'queued', None)]},
    ]


class PureTests(unittest.TestCase):
    def test_platforms(self):
        self.assertEqual(cb.parse_platforms('all'), cb.PLATFORMS)
        self.assertEqual(cb.parse_platforms(''), cb.PLATFORMS)
        self.assertEqual(cb.parse_platforms('web, ios android'), ['android', 'ios', 'web'])
        self.assertEqual(cb.parse_platforms(['WEB']), ['web'])
        with self.assertRaises(cb.CloudError):
            cb.parse_platforms('web,psp')

    def test_remote(self):
        for url in ('https://github.com/octo/space-game.git', 'https://github.com/octo/space-game', 'git@github.com:octo/space-game.git',
                    'ssh://git@github.com/octo/space-game.git', 'https://user@github.com/octo/space-game/'):
            self.assertEqual(cb.parse_github_remote(url), REPO, url)
        self.assertIsNone(cb.parse_github_remote('https://gitlab.com/octo/space-game.git'))

    def test_stub(self):
        template = (HERE.parents[1] / 'platform' / 'cloud-build' / 'aiverse-build.yml').read_text(encoding='utf-8')
        text = cb.render_stub(template, 'v4.2.0', 'games/space', '{"macos": ["self-hosted", "macOS"]}')
        self.assertIn('uses: chromealex/AIVERSE/.github/workflows/game-build.yml@v4.2.0', text)
        self.assertIn('project-path: games/space', text)
        self.assertIn('''runners: '{"macos": ["self-hosted", "macOS"]}\'''', text)
        self.assertNotIn('__', text)
        for bad in (('v1 ; rm', '.', '{}'), ('main', '../x', '{}'), ('main', '.', '{"psp": "x"}'), ('main', '.', "{\"web\": \"it's\"}")):
            with self.assertRaises(cb.CloudError, msg=bad):
                cb.render_stub(template, *bad)

    def test_signing(self):
        s = cb.signing_status(['ANDROID_KEYSTORE_BASE64', 'ANDROID_KEYSTORE_PASSWORD', 'ANDROID_KEY_ALIAS', 'ANDROID_KEY_PASSWORD',
                               'MACOS_CERT_P12_BASE64', 'MACOS_CERT_PASSWORD'])
        self.assertTrue(s['android']['signed'])
        self.assertTrue(s['macos']['signed'])
        self.assertFalse(s['macos']['notarized'])
        self.assertEqual(s['windows']['missing'], ['WINDOWS_CERT_PFX_BASE64', 'WINDOWS_CERT_PASSWORD'])
        self.assertIn('Simulator', s['ios']['withoutSecrets'])

    def test_jobs(self):
        r = cb.summarize_jobs(jobs_fixture(), ['android', 'macos', 'ios', 'web'])
        p = r['platforms']
        self.assertEqual(p['android']['state'], 'success')
        self.assertEqual(p['android']['seconds'], 1200)
        self.assertEqual(p['macos']['state'], 'success')   # the Mac job failed in its iOS step only
        self.assertEqual(p['ios']['state'], 'failure')
        self.assertEqual(p['web']['state'], 'running')
        self.assertEqual(p['web']['step'], 'Smoke test')
        self.assertAlmostEqual(p['web']['progress'], 1 / 3, places=2)
        self.assertNotIn('windows', p)
        self.assertEqual(r['minutes']['macos'], 20.0)
        self.assertEqual(r['minutes']['linux'], 21.0)
        self.assertEqual(r['billedMinutesIfPrivate'], 221.0)

    def test_plan_failure_fails_queued(self):
        jobs = [{'name': 'build / plan', 'status': 'completed', 'conclusion': 'failure', 'steps': []}]
        p = cb.summarize_jobs(jobs, ['web'])['platforms']
        self.assertEqual(p['web']['state'], 'failure')

    def test_running_job_reports_elapsed_but_no_minutes(self):
        start = (cb._dt.datetime.now(cb._dt.timezone.utc) - cb._dt.timedelta(seconds=120)).strftime('%Y-%m-%dT%H:%M:%SZ')
        jobs = [{'name': 'build / build web', 'status': 'in_progress', 'conclusion': None, 'labels': ['ubuntu-latest'],
                 'started_at': start, 'completed_at': None, 'steps': [{'name': 'Package', 'status': 'in_progress'}]}]
        r = cb.summarize_jobs(jobs, ['web'])
        self.assertGreaterEqual(r['platforms']['web']['seconds'], 119)
        self.assertEqual(r['platforms']['web']['step'], 'Package')
        self.assertEqual(r['minutes']['linux'], 0.0)

    def test_runner_noise_is_hidden(self):
        self.assertTrue(cb.runner_noise('Node.js 20 is deprecated. The following actions target Node.js 20 ...'))
        self.assertTrue(cb.runner_noise('setup-java v4 is deprecated and will no longer receive updates.'))
        self.assertTrue(cb.runner_noise('Failed to restore: Cache service responded with 400'))
        self.assertFalse(cb.runner_noise('No ANDROID_KEYSTORE_BASE64 secret: signed with the debug key'))

    def test_apple_notes_split(self):
        notes = [{'annotation_level': 'warning', 'message': 'macOS app is ad-hoc signed: Gatekeeper will ask users to confirm.'},
                 {'annotation_level': 'warning', 'message': 'No Apple signing secrets: iOS Simulator app and Xcode project only.'},
                 {'annotation_level': 'warning', 'message': 'No cached files found at path "x" - downloading and caching emsdk.'},
                 {'annotation_level': 'failure', 'message': 'The run was canceled by @someone.'}]
        mac = cb.platform_notes('macos', 'success', notes)
        ios = cb.platform_notes('ios', 'cancelled', notes)
        self.assertEqual(mac, {'warnings': ['macOS app is ad-hoc signed: Gatekeeper will ask users to confirm.'], 'errors': []})
        self.assertEqual(ios['warnings'], ['No Apple signing secrets: iOS Simulator app and Xcode project only.'])
        self.assertEqual(ios['errors'], ['The run was canceled by @someone.'])

    def test_title(self):
        self.assertEqual(cb.requested_from_title('AIVERSE build android,web studio-1'), ['android', 'web'])
        self.assertIsNone(cb.requested_from_title('Something else'))


class FakeGhTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        t = Path(self.tmp.name)
        self.state = t / 'state'
        self.state.mkdir()
        gh = t / 'gh'
        gh.write_text(FAKE_GH, encoding='utf-8')
        gh.chmod(0o755)
        self.fixtures = {
            'GET user': {'login': 'octo'},
            f'GET repos/{REPO}': {'full_name': REPO, 'private': True, 'default_branch': 'main', 'html_url': 'https://github.com/' + REPO},
            f'GET repos/{REPO}/contents/.github/workflows/aiverse-build.yml': {'sha': 'abc'},
            f'GET repos/{REPO}/actions/secrets': {'secrets': [{'name': 'APPLE_TEAM_ID'}, {'name': 'OTHER'}]},
            f'POST repos/{REPO}/actions/workflows/aiverse-build.yml/dispatches': '',
            f'GET repos/{REPO}/actions/workflows/aiverse-build.yml/runs': {'workflow_runs': []},
            f'GET repos/{REPO}/actions/runs/77': {'id': 77, 'display_title': 'AIVERSE build android,macos,ios,web studio-x',
                                                  'status': 'in_progress', 'html_url': 'u'},
            f'GET repos/{REPO}/actions/runs/77/jobs': {'jobs': jobs_fixture()},
            f'GET repos/{REPO}/check-runs/2/annotations': [{'annotation_level': 'warning', 'message': 'No ANDROID_KEYSTORE_BASE64 secret: debug key'}],
            f'GET repos/{REPO}/check-runs/3/annotations': [],
            f'GET repos/{REPO}/actions/runs/77/artifacts': {'artifacts': [
                {'id': 9, 'name': 'aiverse-android', 'size_in_bytes': 1048576, 'expired': False},
                {'id': 10, 'name': 'aiverse-web', 'size_in_bytes': 5, 'expired': True}]},
            f'POST repos/{REPO}/actions/runs/77/cancel': '',
            'GET repos/chromealex/AIVERSE/contents/.github/workflows/game-build.yml': {'sha': 'def'},
        }
        self.write_fixtures()
        self._find = cb.find_run
        cb.find_run = lambda repo, rid: self._find(repo, rid, tries=1, delay=0)
        if os.name == 'nt':   # a Python script is not a Win32 executable; cloud_build runs *.py with Python
            # (a .cmd wrapper broke on `&` in query strings: cmd.exe split the command line there)
            gh = gh.rename(gh.with_suffix('.py'))
        os.environ['AIVERSE_GH'] = str(gh)
        os.environ['FAKE_GH_STATE'] = str(self.state)
        # the game repository: games/space inside a Git checkout with a GitHub origin and an upstream
        self.remote = t / 'remote.git'
        subprocess.run(['git', 'init', '-q', '--bare', str(self.remote)], check=True)
        self.root = t / 'work'
        self.game = self.root / 'games' / 'space'
        self.game.mkdir(parents=True)
        (self.game / 'game.json').write_text('{"name": "Space Game"}', encoding='utf-8')
        self.git('init', '-q', '-b', 'main')
        self.git('config', 'user.email', 't@example.com')
        self.git('config', 'user.name', 'T')
        self.git('add', '.')
        self.git('commit', '-q', '-m', 'init')
        self.git('remote', 'add', 'origin', str(self.remote))
        self.git('push', '-q', '-u', 'origin', 'main')
        self.git('remote', 'set-url', 'origin', 'https://github.com/' + REPO + '.git')
        self.git('remote', 'set-url', '--push', 'origin', str(self.remote))

    def tearDown(self):
        os.environ.pop('AIVERSE_GH', None)
        cb.find_run = self._find
        self.tmp.cleanup()

    def write_fixtures(self):
        (self.state / 'fixtures.json').write_text(json.dumps(self.fixtures), encoding='utf-8')

    def git(self, *args):
        subprocess.run(['git', '-C', str(self.root), *args], check=True, capture_output=True)

    def run_cmd(self, *argv):
        from io import StringIO
        from contextlib import redirect_stdout
        buf = StringIO()
        with redirect_stdout(buf):
            rc = cb.main(['--json', *argv])
        out = json.loads(buf.getvalue())
        return rc, out

    def calls(self):
        p = self.state / 'calls.jsonl'
        return [json.loads(x) for x in p.read_text().splitlines()] if p.exists() else []

    def test_repo_info(self):
        info = cb.repo_info(str(self.game))
        self.assertEqual(info['repository'], REPO)
        self.assertEqual(info['projectPath'], 'games/space')
        self.assertEqual(info['branch'], 'main')
        self.assertEqual(info['unpushedCommits'], 0)
        self.assertFalse(info['workflowLocal'])

    def test_check(self):
        rc, out = self.run_cmd('check', '--project', str(self.game))
        self.assertEqual(rc, 0)
        r = out['result']
        self.assertEqual(r['login'], 'octo')
        self.assertTrue(r['repository']['private'])
        self.assertTrue(r['workflowOnDefaultBranch'])
        self.assertFalse(r['signing']['ios']['signed'])
        self.assertTrue(r['ready'], r['problems'])

    def test_setup_push(self):
        rc, out = self.run_cmd('setup', '--project', str(self.game))
        self.assertEqual(rc, 0, out)
        wf = (self.root / cb.WORKFLOW_PATH).read_text()
        self.assertIn('game-build.yml@v' + cb.engine_version() if cb.engine_version() else 'game-build.yml@', wf)
        self.assertIn('project-path: games/space', wf)
        self.assertIn('games/space/Builds/', (self.root / '.gitignore').read_text())
        rc, out = self.run_cmd('setup', '--project', str(self.game))
        self.assertFalse(out['result']['written'])
        (self.game / 'other.txt').write_text('x')
        self.git('add', 'games/space/other.txt')
        rc, out = self.run_cmd('push', '--project', str(self.game))
        self.assertEqual(rc, 1)
        self.assertIn('other files are staged', out['error'])
        self.git('reset', '-q')
        rc, out = self.run_cmd('push', '--project', str(self.game))
        self.assertEqual(rc, 0, out)
        log = subprocess.run(['git', '--git-dir', str(self.remote), 'log', '--name-only', '--format=%s', '-1', 'main'],
                             capture_output=True, text=True).stdout
        self.assertIn('Add AIVERSE cloud build workflow', log)
        self.assertIn(cb.WORKFLOW_PATH, log)
        self.assertNotIn('other.txt', log)

    def test_start_dispatches_and_refuses_unpushed(self):
        rc, out = self.run_cmd('start', '--project', str(self.game), '--platforms', 'web,android', '--protect')
        self.assertEqual(rc, 0, out)
        dispatch = next(c for c in self.calls() if '-X' in c['args'] and 'POST' in c['args'])
        body = json.loads(dispatch['stdin'])
        self.assertEqual(body['ref'], 'main')
        self.assertEqual(body['inputs']['platforms'], 'android,web')
        self.assertEqual(body['inputs']['protect'], 'true')
        self.assertTrue(body['inputs']['request-id'].startswith('studio-'))
        rc, out = self.run_cmd('start', '--project', str(self.game), '--config', 'Debug', '--protect')
        self.assertIn('Release-only', out['error'])
        (self.game / 'x.txt').write_text('x')
        self.git('add', '.')
        self.git('commit', '-q', '-m', 'local')
        rc, out = self.run_cmd('start', '--project', str(self.game))
        self.assertEqual(rc, 1)
        self.assertIn('not pushed', out['error'])

    def test_status_cancel_download(self):
        rc, out = self.run_cmd('status', '--project', str(self.game), '--run', '77')
        self.assertEqual(rc, 0, out)
        r = out['result']
        self.assertEqual(r['platforms']['android']['warnings'], ['No ANDROID_KEYSTORE_BASE64 secret: debug key'])
        self.assertEqual(r['platforms']['ios']['state'], 'failure')
        self.assertEqual([a['name'] for a in r['artifacts']], ['aiverse-android', 'aiverse-web'])
        rc, out = self.run_cmd('cancel', '--project', str(self.game), '--run', '77')
        self.assertTrue(out['result']['cancelled'])
        rc, out = self.run_cmd('download', '--project', str(self.game), '--run', '77')
        self.assertEqual(rc, 0, out)
        self.assertEqual(list(out['result']['files']), ['android'])   # the expired web artifact is skipped
        self.assertTrue((self.game / 'Builds' / 'cloud' / '77' / 'android' / 'aiverse-android.zip').is_file())

    def test_secret_set(self):
        f = Path(self.tmp.name) / 'v.txt'
        f.write_text('TEAM123\n')
        rc, out = self.run_cmd('secret-set', '--project', str(self.game), '--name', 'APPLE_TEAM_ID', '--value-file', str(f))
        self.assertEqual(rc, 0, out)
        self.assertFalse(f.exists(), 'the value file is deleted after reading')
        call = [c for c in self.calls() if c['args'][:1] == ['secret']][-1]
        self.assertEqual(call['stdin'], 'TEAM123')
        self.assertNotIn('TEAM123', ' '.join(call['args']))
        f.write_text('x')
        rc, out = self.run_cmd('secret-set', '--project', str(self.game), '--name', 'AWS_KEY', '--value-file', str(f))
        self.assertIn('unknown secret', out['error'])

    def test_not_github(self):
        self.git('remote', 'set-url', 'origin', 'https://gitlab.com/octo/x.git')
        rc, out = self.run_cmd('start', '--project', str(self.game))
        self.assertIn('not a github.com repository', out['error'])


if __name__ == '__main__':
    unittest.main()
