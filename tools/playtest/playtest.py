#!/usr/bin/env python3
"""Agent playtest: bots play every map of a game over several seeds; crashes, dead ends and stuck objects are reported
with frames and replays, plus bot-vs-bot balance numbers (docs/playtest.md).

  python3 tools/playtest/playtest.py --headless <build>/aiverse_headless --project templates/skirmish \
      [--seeds 1,2,3] [--maps maps/valley.json,...] [--max-seconds 900] [--jobs 2] [--out playtest-out] \
      [--difficulty 1] [--stuck-seconds 30] [--dead-end-seconds 180] [--no-frames] [--no-twin]

Each map x seed runs `aiverse_headless --playtest OUT` in its own process, so a hard crash (signal, abort) or a hang is
caught here and recorded as a "crash" run with the last tick the runner reported, its partial replay and the exact repro
command (the simulation is deterministic: the same seed reproduces the crash). The runner itself records stuck objects,
dead ends, idle players, frozen worlds, script errors, timeouts and nondeterminism (replay re-simulation), with a top-down
frame per incident. At the end `aiverse_headless --playtest-report OUT` writes OUT/summary.json, report.md and
report.html. Exit code 1 when any run crashed, hit a script error or was nondeterministic.
"""
import argparse
import concurrent.futures
import importlib.util
import json
import re
import signal
import subprocess
import sys
import time
from pathlib import Path

_spec = importlib.util.spec_from_file_location('sweep', Path(__file__).resolve().parents[1] / 'bots' / 'sweep.py')
sweep = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(sweep)

TICK = re.compile(r'^Playtest-tick: (\d+)', re.M)


def run_id(map_file, seed):
    return f'{Path(map_file).stem}-s{seed}'


def signal_name(code):
    if code is None:
        return 'hang'
    if code < 0:
        try:
            return signal.Signals(-code).name
        except ValueError:
            return f'signal {-code}'
    return f'exit code {code}'


def crash_run(out, map_file, seed, args, code, stdout, stderr, wall):
    """Run record for a runner that died before writing its own (Observer::toJson shape, schema aiverse.playtest.run/1)."""
    rid = run_id(map_file, seed)
    ticks = [int(t) for t in TICK.findall(stdout or '')]
    last = ticks[-1] if ticks else 0
    tail = [l for l in (stderr or '').splitlines() if l.strip()][-6:]
    what = 'runner hung: no result after %.0f s wall time' % wall if code is None else 'runner died (%s)' % signal_name(code)
    run = {
        'schema': 'aiverse.playtest.run/1', 'id': rid, 'map': map_file, 'seed': seed, 'ticks': last, 'tickRate': 0,
        'seconds': 0, 'result': 0, 'winner': 'none (crash)', 'players': [], 'frames': [],
        'incidents': [{'kind': 'crash', 'failure': True, 'tick': last, 'second': 0,
                       'detail': what + ' after tick %d' % last + ('; ' + ' | '.join(tail) if tail else '')}],
        'repro': repro(args, map_file, seed),
    }
    partial = Path(out) / 'replays' / (rid + '.partial.rpl')
    if partial.is_file():
        run['replay'] = 'replays/' + partial.name
    return run


def repro(args, map_file, seed):
    return (f'aiverse_headless --project {args.project} --map {map_file} --seed {seed} --max-seconds {args.max_seconds} '
            f'--playtest {args.out}')


def command(args, map_file, seed):
    cmd = [args.headless, '--project', str(args.project), '--map', map_file, '--seed', str(seed),
           '--max-seconds', str(args.max_seconds), '--playtest', str(args.out), '--quiet',
           '--difficulty', str(args.difficulty)]
    for flag, value in (('--stuck-seconds', args.stuck_seconds), ('--dead-end-seconds', args.dead_end_seconds),
                        ('--idle-seconds', args.idle_seconds), ('--frozen-seconds', args.frozen_seconds)):
        if value:
            cmd += [flag, str(value)]
    if args.no_frames:
        cmd.append('--no-frames')
    if args.no_twin:
        cmd.append('--no-twin')
    return cmd


def play(args, map_file, seed):
    cmd = command(args, map_file, seed)
    t0 = time.time()
    limit = args.wall_timeout or max(600, args.max_seconds * 2)
    try:
        p = subprocess.run(cmd, capture_output=True, text=True, timeout=limit)
        code, out, err = p.returncode, p.stdout, p.stderr
    except subprocess.TimeoutExpired as e:
        code = None
        out = e.stdout.decode(errors='replace') if isinstance(e.stdout, bytes) else (e.stdout or '')
        err = e.stderr.decode(errors='replace') if isinstance(e.stderr, bytes) else (e.stderr or '')
    run_file = Path(args.out) / 'runs' / (run_id(map_file, seed) + '.json')
    if code in (0, 1) and run_file.is_file():
        return map_file, seed, 'ok', out
    if code == 2 and not run_file.is_file() and 'error:' in (err or ''):
        # load / setup error: the game did not start; still a failed run with the message
        run = crash_run(args.out, map_file, seed, args, 2, out, err, time.time() - t0)
        run['incidents'][0]['kind'] = 'script-error' if 'script' in err.lower() else 'crash'
        run['incidents'][0]['detail'] = 'setup failed: ' + err.strip().splitlines()[-1]
    else:
        run = crash_run(args.out, map_file, seed, args, code, out, err, time.time() - t0)
    run_file.parent.mkdir(parents=True, exist_ok=True)
    run_file.write_text(json.dumps(run, indent=2), encoding='utf-8')
    return map_file, seed, 'crash', out


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    ap.add_argument('--headless', required=True)
    ap.add_argument('--project', required=True, type=Path)
    ap.add_argument('--seeds', default='1,2,3')
    ap.add_argument('--maps', default='')
    ap.add_argument('--max-seconds', type=int, default=900)
    ap.add_argument('--jobs', type=int, default=1)
    ap.add_argument('--out', default='playtest-out')
    ap.add_argument('--difficulty', type=int, default=1)
    ap.add_argument('--stuck-seconds', type=float, default=0)
    ap.add_argument('--dead-end-seconds', type=float, default=0)
    ap.add_argument('--idle-seconds', type=float, default=0)
    ap.add_argument('--frozen-seconds', type=float, default=0)
    ap.add_argument('--wall-timeout', type=float, default=0, help='kill a runner after this many wall seconds (default: max(600, 2 x max-seconds))')
    ap.add_argument('--no-frames', action='store_true')
    ap.add_argument('--no-twin', action='store_true', help='skip the replay re-simulation (determinism) check')
    args = ap.parse_args(argv)
    maps = [m for m in args.maps.split(',') if m] or sweep.game_maps(args.project)
    seeds = [int(s) for s in args.seeds.split(',') if s]
    out = Path(args.out)
    (out / 'runs').mkdir(parents=True, exist_ok=True)
    for old in (out / 'runs').glob('*.json'):
        old.unlink()   # a report covers exactly this invocation
    jobs = [(m, s) for m in maps for s in seeds]
    with concurrent.futures.ThreadPoolExecutor(max_workers=max(1, args.jobs)) as ex:
        for map_file, seed, status, _ in ex.map(lambda j: play(args, *j), jobs):
            print(f'{map_file} seed {seed}: {status}', flush=True)
    rep = subprocess.run([args.headless, '--playtest-report', str(out)], capture_output=True, text=True)
    sys.stdout.write(rep.stdout)
    sys.stderr.write(rep.stderr)
    return rep.returncode


if __name__ == '__main__':
    sys.exit(main())
