"""Incremental WGSL packaging with synthetic graphics and compute records."""
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

TOOL = Path(__file__).resolve().parents[2] / 'tools/webgpu/wgsl_pack.py'
HEADER = b'AIVERSE-WGSL 2\n'
BASE = (HEADER + b'M 3\na\nbM 1\nfP 0000000000000001 0000000000000002 0 1\n'
        b'C 0000000000000003 1\n')
NAME = '0000000000000004.comp'


class ExtendPack(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.pack = self.root / 'out.pack'
        self.pack.write_bytes(BASE)
        self.shader = self.root / (NAME + '.wgsl')
        self.shader.write_bytes(b'code')
        self.report()

    def report(self, **fields):
        entry = dict(stage='comp', tint=True)
        entry.update(fields)
        (self.root / 'report.json').write_text(json.dumps({'shaders': {NAME: entry}}))

    def invoke(self, success=True, extend=True):
        args = [sys.executable, str(TOOL), '--wgsl', str(self.root), '--out', str(self.pack)]
        if extend:
            args += ['--base-pack', str(self.pack)]
        before = self.pack.read_bytes()
        run = subprocess.run(args, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        self.assertEqual(run.returncode == 0, success, run.stderr)
        if not success:
            self.assertEqual(before, self.pack.read_bytes())
        return self.pack.read_bytes()

    def test_graphics_survive_and_repeat_is_stable(self):
        expected = BASE.replace(b'P ', b'M 4\ncodeP ') + b'C 0000000000000004 2\n'
        self.assertEqual(self.invoke(), expected)
        self.assertEqual(self.invoke(), expected)
        self.shader.write_bytes(b'changed')
        self.invoke(False)

    def test_existing_text_is_shared(self):
        self.shader.write_bytes(b'f')
        self.assertEqual(self.invoke(), BASE + b'C 0000000000000004 1\n')

    def test_reject_incomplete(self):
        for fields in [dict(tint=False), dict(browser=False), dict(stage='pair')]:
            self.report(**fields)
            self.invoke(False)

    def test_invalid_base_is_not_overwritten(self):
        for bad in [HEADER, b'AIVERSE-WGSL 1\n', BASE[:-1], BASE + b'M 5\nx',
                    BASE + b'C 0000000000000003 0\n', BASE + b'C 0000000000000005 2\n']:
            self.pack.write_bytes(bad)
            self.invoke(False)

    def test_standalone_still_rebuilds(self):
        self.assertEqual(self.invoke(extend=False), HEADER + b'M 4\ncodeC 0000000000000004 0\n')


if __name__ == '__main__':
    unittest.main()
