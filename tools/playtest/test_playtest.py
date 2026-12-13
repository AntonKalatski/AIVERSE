#!/usr/bin/env python3
"""Unit tests for tools/playtest/playtest.py with a fake runner (no engine binary needed): a hard crash and a hang are
turned into "crash" runs with the last reported tick, partial replay and repro; normal runs are left to the runner."""
import importlib.util
import json
import os
import stat
import sys
import tempfile
import unittest
from pathlib import Path

spec = importlib.util.spec_from_file_location('playtest', Path(__file__).with_name('playtest.py'))
playtest = importlib.util.module_from_spec(spec); spec.loader.exec_module(playtest)

FAKE = r'''#!PYTHON
import json, os, signal, sys, time
from pathlib import Path
a = sys.argv[1:]
if a[0] == '--playtest-report':
    runs = [json.loads(p.read_text()) for p in sorted(Path(a[1], 'runs').glob('*.json'))]
    failed = any(i.get('failure') for r in runs for i in r['incidents'])
    Path(a[1], 'summary.json').write_text(json.dumps({'runs': len(runs), 'failed': failed}))
    print('Playtest report: fake', len(runs))
    sys.exit(1 if failed else 0)
opt = {a[i]: a[i + 1] for i in range(len(a) - 1) if a[i].startswith('--')}
out, seed, m = Path(opt['--playtest']), int(opt['--seed']), Path(opt['--map']).stem
rid = f'{m}-s{seed}'
print('Playtest-tick: 20'); print('Playtest-tick: 40', flush=True)
if seed == 2:
    (out / 'replays').mkdir(parents=True, exist_ok=True)
    (out / 'replays' / (rid + '.partial.rpl')).write_bytes(b'RTRP')
    sys.stderr.write('boom in Combat.cpp\n'); sys.stderr.flush()
    os.kill(os.getpid(), signal.SIGSEGV)
if seed == 3:
    time.sleep(30)
(out / 'runs').mkdir(parents=True, exist_ok=True)
(out / 'runs' / (rid + '.json')).write_text(json.dumps({'id': rid, 'result': 1, 'incidents': [], 'players': []}))
'''


class PlaytestDriverTest(unittest.TestCase):
    # The fake headless is a Python script that kills itself with SIGSEGV: POSIX only (no Win32
    # executable, no signal-terminated exit status on Windows).
    @unittest.skipIf(os.name == 'nt', 'fake headless relies on POSIX signals and a script executable')
    def test_crash_hang_and_ok(self):
        with tempfile.TemporaryDirectory() as tmp:
            tmp = Path(tmp)
            fake = tmp / 'fake_headless'
            fake.write_text(FAKE.replace('PYTHON', sys.executable), encoding='utf-8')
            fake.chmod(fake.stat().st_mode | stat.S_IEXEC)
            project = tmp / 'game'
            (project / 'maps').mkdir(parents=True)
            (project / 'game.json').write_text(json.dumps({'maps': ['maps/a.json']}))
            out = tmp / 'out'
            code = playtest.main(['--headless', str(fake), '--project', str(project), '--seeds', '1,2,3', '--out', str(out),
                                  '--max-seconds', '60', '--wall-timeout', '3', '--jobs', '3'])
            self.assertEqual(code, 1)
            runs = {p.stem: json.loads(p.read_text()) for p in (out / 'runs').glob('*.json')}
            self.assertEqual(sorted(runs), ['a-s1', 'a-s2', 'a-s3'])
            self.assertEqual(runs['a-s1']['incidents'], [])
            crash = runs['a-s2']['incidents'][0]
            self.assertEqual((crash['kind'], crash['failure'], crash['tick']), ('crash', True, 40))
            self.assertIn('SIGSEGV', crash['detail'])
            self.assertIn('boom in Combat.cpp', crash['detail'])
            self.assertEqual(runs['a-s2']['replay'], 'replays/a-s2.partial.rpl')
            self.assertIn('--seed 2', runs['a-s2']['repro'])
            self.assertIn('hung', runs['a-s3']['incidents'][0]['detail'])
            self.assertEqual(json.loads((out / 'summary.json').read_text()), {'runs': 3, 'failed': True})

    def test_command_flags(self):
        class A: pass
        a = A()
        a.headless, a.project, a.max_seconds, a.out, a.difficulty = 'h', Path('g'), 60, 'o', 2
        a.stuck_seconds, a.dead_end_seconds, a.idle_seconds, a.frozen_seconds = 10, 0, 0, 5
        a.no_frames, a.no_twin = True, False
        cmd = playtest.command(a, 'maps/x.json', 4)
        self.assertIn('--stuck-seconds', cmd)
        self.assertIn('--frozen-seconds', cmd)
        self.assertNotIn('--dead-end-seconds', cmd)
        self.assertIn('--no-frames', cmd)
        self.assertEqual(cmd[cmd.index('--seed') + 1], '4')


if __name__ == '__main__':
    unittest.main()
