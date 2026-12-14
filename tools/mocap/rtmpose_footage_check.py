#!/usr/bin/env python3
"""Run the in-engine neural pose estimator (RTMPose through SYNAPSE) on real footage and compare it with a reference.

    python3 tools/mocap/rtmpose_footage_check.py <aiverse_modeling> <engine-root> --video clip.mp4 \
        --model end2end.onnx --preset rtmpose-halpe26 --reference clip_pixels.json --out report.json

The clip is converted to Motion-JPEG (.mov, original size, no sound) with ffmpeg, because REEL decodes that on every
platform. The estimate runs through the real mocap_estimate operation (flag AIVERSE_VIDEO_MOCAP=ON build), then
mocap_process (clean, lift, feet). The reference is an image-space keypoint file of the same clip (for example the
MediaPipe sidecar output, tools/mocap/mediapipe_landmarks.py --image); it is imported with mocap_import and the 12 limb
joints are compared frame by frame in pixels and as PCK (share within 0.2 of the reference torso height).

--candidate FILE skips the estimator and imports FILE instead (self-check of the comparison without a model).
The report holds no local paths; it is safe to commit as evidence.
"""
import argparse
import json
import math
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

LIMBS = ['leftHip', 'rightHip', 'leftKnee', 'rightKnee', 'leftAnkle', 'rightAnkle',
         'leftShoulder', 'rightShoulder', 'leftElbow', 'rightElbow', 'leftWrist', 'rightWrist']


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('cli')
    ap.add_argument('root')
    ap.add_argument('--video', required=True)
    ap.add_argument('--model')
    ap.add_argument('--preset', default='rtmpose-halpe26')
    ap.add_argument('--reference')
    ap.add_argument('--candidate')
    ap.add_argument('--label', default='')
    ap.add_argument('--out')
    a = ap.parse_args()
    if not a.model and not a.candidate:
        sys.exit('give --model (ONNX) or --candidate (keypoint file)')

    with tempfile.TemporaryDirectory() as tmp:
        proj = Path(tmp)
        (proj / 'game.json').write_text('{"name":"Mocap check","id":"mocap_check","maps":[]}')
        (proj / 'rules.json').write_text('{"types":{"object":{}}}')
        for d in ('video', 'capture', 'models'):
            (proj / d).mkdir()

        def call(op, **kw):
            line = json.dumps({'op': op, 'arguments': kw})
            p = subprocess.run([a.cli, tmp, a.root], text=True, input=line + '\n', capture_output=True, timeout=3600)
            if p.returncode != 0:
                sys.exit(f'{op}: exit {p.returncode}\n{p.stderr[-2000:]}')
            return json.loads(p.stdout.splitlines()[-1])

        report = {'label': a.label or Path(a.video).stem, 'preset': a.preset if a.model else None,
                  'model': Path(a.model).name if a.model else None}
        if a.candidate:
            shutil.copy(a.candidate, proj / 'capture' / 'candidate.json')
            r = call('mocap_import', name='est', file='capture/candidate.json')
            report['estimate'] = {'source': 'candidate file'}
        else:
            subprocess.run(['ffmpeg', '-v', 'error', '-y', '-noautorotate', '-i', a.video, '-an', '-c:v', 'mjpeg',
                            '-q:v', '3', '-pix_fmt', 'yuvj420p', str(proj / 'video' / 'clip.mov')], check=True)
            shutil.copy(a.model, proj / 'models' / 'pose.onnx')
            r = call('mocap_estimate', name='est', video='video/clip.mov', estimator='neural',
                     options={'model': 'models/pose.onnx', 'preset': a.preset})
            report['estimate'] = {k: r.get(k) for k in ('people', 'pictures') if k in r}
        if 'error' in r:
            sys.exit(f'estimate failed: {r["error"]}')
        cap = r['capture']
        report['capture'] = {k: cap.get(k) for k in ('space', 'frames', 'fps', 'image', 'coverage')}

        proc = call('mocap_process', name='est', out='est_3d')
        if 'error' in proc:
            report['process'] = {'error': proc['error']}
        else:
            report['process'] = {k: v for k, v in proc.items() if k not in ('capture', 'summary')}
            got = call('mocap_get', name='est_3d', contacts=True)
            c = got.get('contacts') or {}
            report['contacts'] = {s: c.get(s, '').count('1') for s in ('left', 'right')}

        if a.reference:
            shutil.copy(a.reference, proj / 'capture' / 'reference.json')
            ref = call('mocap_import', name='ref', file='capture/reference.json')
            if 'error' in ref:
                sys.exit(f'reference import failed: {ref["error"]}')

            def frames(name, total):
                out, at = [], 0
                while at < total:
                    g = call('mocap_get', name=name, **{'from': at, 'count': 600})
                    out += g['frameData']; at += 600
                    names = g['joints']
                return out, names
            ef, names = frames('est', cap['frames'])
            rf, _ = frames('ref', ref['capture']['frames'])
            idx = {n: i for i, n in enumerate(names)}

            def pt(f, n):
                i = idx[n]
                return (f['p'][3 * i], f['p'][3 * i + 1]) if f['c'][i] >= 0.3 else None
            errs, pck_hit, pck_all, per = [], 0, 0, {n: [] for n in LIMBS}
            for fe, fr in zip(ef, rf):
                ls, rs, lh, rh = (pt(fr, n) for n in ('leftShoulder', 'rightShoulder', 'leftHip', 'rightHip'))
                if not all((ls, rs, lh, rh)):
                    continue
                torso = math.dist(((ls[0] + rs[0]) / 2, (ls[1] + rs[1]) / 2), ((lh[0] + rh[0]) / 2, (lh[1] + rh[1]) / 2))
                for n in LIMBS:
                    pe, pr = pt(fe, n), pt(fr, n)
                    if not pr:
                        continue
                    pck_all += 1
                    if not pe:
                        continue
                    d = math.dist(pe, pr)
                    errs.append(d); per[n].append(d)
                    pck_hit += d <= 0.2 * torso
            report['compare'] = {
                'reference': Path(a.reference).name, 'framesCompared': min(len(ef), len(rf)),
                'meanPx': round(sum(errs) / max(1, len(errs)), 2),
                'medianPx': round(sorted(errs)[len(errs) // 2], 2) if errs else None,
                'pck@0.2torso': round(pck_hit / max(1, pck_all), 4),
                'perJointMeanPx': {n: round(sum(v) / len(v), 1) for n, v in per.items() if v}}

    text = json.dumps(report, indent=2)
    print(text)
    if a.out:
        Path(a.out).write_text(text + '\n')


if __name__ == '__main__':
    main()
