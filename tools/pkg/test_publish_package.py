#!/usr/bin/env python3
"""Tests of tools/pkg/publish_package.py against a local catalog repository (no network, no gh)."""
from __future__ import annotations

import json
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import publish_package as pub  # noqa: E402

CHECK_STUB = '''import json, pathlib, sys
errors = 0
for m in pathlib.Path('.').glob('*/*/aiverse.package.json'):
    d = json.loads(m.read_text())
    if d['id'] != m.parent.name or d['category'] != m.parent.parent.name: errors += 1
    if not (m.parent / 'README.md').is_file(): errors += 1
print(f'{errors} errors')
sys.exit(1 if errors else 0)
'''


def git(*args, cwd):
    subprocess.run(['git', *args], cwd=cwd, check=True, capture_output=True)


class PublishPackageTest(unittest.TestCase):
    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp(prefix='pubtest-'))
        self.pkg = self.tmp / 'pack'
        (self.pkg / 'files').mkdir(parents=True)
        (self.pkg / 'aiverse.package.json').write_text(json.dumps({
            'schema': 2, 'id': 'test-props', 'version': '1.0.0', 'kind': 'content', 'category': 'models',
            'title': 'Test props', 'summary': 's', 'license': 'MIT', 'minEngine': '4.1.0',
            'install': {'mount': 'models/test-props'}}))
        (self.pkg / 'README.md').write_text('# Test props\n')
        (self.pkg / 'preview.jpg').write_bytes(b'\xff\xd8jpeg')
        (self.pkg / 'files' / 'crate.glb').write_bytes(b'glTF' + bytes(60))
        src = self.tmp / 'src'
        (src / 'tools').mkdir(parents=True)
        (src / 'tools' / 'catalog.py').write_text(CHECK_STUB)
        (src / 'models').mkdir()
        (src / 'models' / '.keep').write_text('')
        git('init', '-q', '-b', 'main', cwd=src)
        git('add', '-A', cwd=src)
        git('-c', 'user.name=t', '-c', 'user.email=t@t', 'commit', '-q', '-m', 'catalog', cwd=src)
        self.remote = self.tmp / 'catalog.git'
        git('clone', '-q', '--bare', str(src), str(self.remote), cwd=self.tmp)

    def test_plan_lists_files_and_token_changes_with_content(self):
        p = pub.plan(self.pkg, 'owner/AIVERSE-PACKAGES')
        self.assertEqual(p['target'], 'models/test-props')
        self.assertEqual(p['branch'], 'pack/test-props-1.0.0')
        self.assertEqual(p['count'], 4)
        self.assertTrue(p['needsConfirmation'])
        (self.pkg / 'files' / 'crate.glb').write_bytes(b'glTF' + bytes(61))
        self.assertNotEqual(pub.plan(self.pkg, 'owner/AIVERSE-PACKAGES')['confirm'], p['confirm'])

    def test_wrong_token_is_refused_before_anything_happens(self):
        with self.assertRaises(pub.PublishError):
            pub.publish(self.pkg, 'owner/AIVERSE-PACKAGES', 'deadbeef', True, str(self.remote), None, None)

    def test_dry_run_commits_package_and_runs_catalog_check(self):
        token = pub.plan(self.pkg, 'owner/AIVERSE-PACKAGES')['confirm']
        work = self.tmp / 'work'
        r = pub.publish(self.pkg, 'owner/AIVERSE-PACKAGES', token, True, str(self.remote), work, None)
        self.assertTrue(r['dryRun'])
        self.assertFalse(r['pushed'])
        self.assertEqual(r['check'], '0 errors')
        self.assertTrue((work / 'catalog' / 'models' / 'test-props' / 'files' / 'crate.glb').is_file())
        log = subprocess.run(['git', 'log', '--oneline', '-1'], cwd=work / 'catalog', capture_output=True, text=True)
        self.assertIn('test-props 1.0.0', log.stdout)

    def test_push_to_branch(self):
        token = pub.plan(self.pkg, 'owner/AIVERSE-PACKAGES')['confirm']
        r = pub.publish(self.pkg, 'owner/AIVERSE-PACKAGES', token, False, str(self.remote), None, str(self.remote))
        self.assertTrue(r['pushed'])
        out = subprocess.run(['git', 'ls-tree', '-r', '--name-only', 'pack/test-props-1.0.0'], cwd=self.remote,
                             capture_output=True, text=True).stdout
        self.assertIn('models/test-props/aiverse.package.json', out)
        self.assertIn('models/test-props/files/crate.glb', out)

    def test_published_version_and_official_are_refused(self):
        src = self.tmp / 'src'
        (src / 'models' / 'test-props').mkdir(parents=True)
        (src / 'models' / 'test-props' / 'versions.json').write_text(json.dumps({'versions': {'1.0.0': {}}}))
        git('add', '-A', cwd=src)
        git('-c', 'user.name=t', '-c', 'user.email=t@t', 'commit', '-q', '-m', 'published', cwd=src)
        token = pub.plan(self.pkg, 'owner/AIVERSE-PACKAGES')['confirm']
        with self.assertRaisesRegex(pub.PublishError, 'already published'):
            pub.publish(self.pkg, 'owner/AIVERSE-PACKAGES', token, True, str(src), None, None)
        m = json.loads((self.pkg / 'aiverse.package.json').read_text())
        m['official'] = True
        (self.pkg / 'aiverse.package.json').write_text(json.dumps(m))
        with self.assertRaises(pub.PublishError):
            pub.plan(self.pkg, 'owner/AIVERSE-PACKAGES')

    def test_cli_json_plan(self):
        r = subprocess.run([sys.executable, str(Path(pub.__file__)), '--json', '--package', str(self.pkg), '--plan'],
                           capture_output=True, text=True)
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertTrue(json.loads(r.stdout)['result']['needsConfirmation'])


if __name__ == '__main__':
    unittest.main()
