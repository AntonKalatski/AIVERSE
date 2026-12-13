#!/usr/bin/env python3
"""Example external Motion Director provider (protocol aiverse.motion/1).

Reads one request (JSON) on stdin and writes one reply (JSON) on stdout. Replace `generate` with a call to your own
model (a local server, a Python ML stack, a cloud API). This example walks the root along the sequence's path at the
pace of its timing keys (linear between keys) and sways the spine; it ignores effectors on purpose, so Studio shows
the host's audit reporting them as not met.

Install: copy this file and sway.provider.json into the user's provider home (AIVERSE_MOTION_PROVIDER_HOME, or
~/.aiverse/MotionProviders, %LOCALAPPDATA%\\AIVERSE\\MotionProviders on Windows) and fix the script path in "command".
Projects never carry provider commands, so opening a project cannot start a program."""
import json
import math
import sys


def polyline(points):
    """Cumulative lengths along the path points (linear segments)."""
    acc = [0.0]
    for a, b in zip(points, points[1:]):
        acc.append(acc[-1] + math.dist(a, b))
    return acc


def at_distance(points, acc, d):
    d = max(0.0, min(d, acc[-1]))
    for i in range(1, len(acc)):
        if d <= acc[i] or i == len(acc) - 1:
            seg = acc[i] - acc[i - 1]
            u = 0.0 if seg <= 0 else (d - acc[i - 1]) / seg
            a, b = points[i - 1], points[i]
            return [a[k] + (b[k] - a[k]) * u for k in range(3)], [b[0] - a[0], b[2] - a[2]]
    return list(points[0]), [0.0, 1.0]


def distance_at(timing, t, total, duration):
    """Distance along the path at time t: linear between timing keys, constant speed when there are none."""
    if not timing:
        return total * min(max(t / duration, 0.0), 1.0) if duration > 0 else 0.0
    if t <= timing[0]['t']:
        return timing[0]['d']
    for a, b in zip(timing, timing[1:]):
        if t <= b['t']:
            u = (t - a['t']) / max(b['t'] - a['t'], 1e-6)
            return a['d'] + (b['d'] - a['d']) * u
    return timing[-1]['d']


def generate(request):
    seq = request['sequence']
    nodes = request['skeleton']['nodes']
    names = {n['name']: n for n in nodes}
    duration, fps = float(seq['duration']), float(seq['fps'])
    frames = int(round(duration * fps)) + 1
    times = [min(duration, f / fps) for f in range(frames)]
    channels = []
    root = seq.get('root')
    root_bone = next((n for n in nodes if n['parent'] < 0), None)
    if root and root_bone and len(root.get('path', [])) >= 2 and root.get('interpolation') == 'linear':
        points = root['path']
        acc = polyline(points)
        bind = root_bone['t']
        tvals, rvals = [], []
        for t in times:
            p, direction = at_distance(points, acc, distance_at(root.get('timing', []), t, acc[-1], duration))
            tvals.append([bind[0] + p[0], bind[1] + p[1], bind[2] + p[2]])
            yaw = math.atan2(direction[0], direction[1]) if root.get('facing', 'path') == 'path' else 0.0
            rvals.append([0.0, math.sin(yaw / 2), 0.0, math.cos(yaw / 2)])
        channels.append({'node': root_bone['name'], 'path': 'translation', 'interpolation': 'linear', 'times': times, 'values': tvals})
        channels.append({'node': root_bone['name'], 'path': 'rotation', 'interpolation': 'linear', 'times': times, 'values': rvals})
    spine = request.get('roles', {}).get('Spine', 'spine').split('/')[-1]
    if spine in names:
        amp = float(request.get('params', {}).get('sway', 0.15))
        vals = []
        for t in times:
            a = amp * math.sin(2 * math.pi * t)
            vals.append([0.0, 0.0, math.sin(a / 2), math.cos(a / 2)])
        channels.append({'node': spine, 'path': 'rotation', 'interpolation': 'linear', 'times': times, 'values': vals})
    return {'id': seq.get('name') or 'motion', 'channels': channels}


def main():
    try:
        request = json.load(sys.stdin)
        if request.get('protocol') != 'aiverse.motion/1':
            raise ValueError('unsupported protocol ' + str(request.get('protocol')))
        reply = {'ok': True, 'clip': generate(request)}
    except Exception as e:  # report, never crash silently: the host shows the error in Studio
        reply = {'ok': False, 'error': str(e)}
    json.dump(reply, sys.stdout)


if __name__ == '__main__':
    main()
