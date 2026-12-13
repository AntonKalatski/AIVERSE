#!/usr/bin/env python3
"""WGSL translation coverage of the engine shader corpus (WebGPU web backend, stage W0).

Input: a directory written by a native Vulkan run with AIVERSE_SHADER_CORPUS_DIR=<dir>
(engine/gfx/vulkan/VkShaderCompiler.cpp): <fnv>.<stage>.glsl + <fnv>.<stage>.spv per program,
stage = vert | frag | comp | rq.

Step 1 (this script): optional GLSL -> SPIR-V with the WebGPU prelude (--glsl-tool,
tools/webgpu/glsl_webgpu_spv.cpp), then SPIR-V -> WGSL with Tint (`tint --format wgsl`). Writes <out>/<name>.wgsl
for each success and <out>/report.json with per-shader status and the first error line.
Step 2: tools/webgpu/validate_wgsl.mjs compiles every WGSL module in a real browser (WebGPU)
and adds the browser verdict to the same report.

    python3 tools/webgpu/wgsl_corpus.py --corpus $CORPUS --out $OUT --tint $TINT_BIN

Graphics programs: a native run also leaves <vertex fnv>-<fragment fnv>.pair markers. With --glsl-tool and
markers present, each pair is linked and translated as one program (<pair>.vert.wgsl + <pair>.frag.wgsl,
report stage "pair") so varying locations match; lone vert/frag files are then skipped. Compute stays per file.
tools/webgpu/wgsl_pack.py packs the results for the runtime (stage W2+).

Ray-query programs (rq) are counted separately: WebGPU has no ray queries, they stay on the
existing non-RT paths in the browser.
"""
import argparse
import collections
import concurrent.futures
import json
import os
import re
import subprocess
import sys


# Combined GLSL samplers (`sampler2D texN`, group 0) split into a texture that keeps its binding and a
# sampler moved to group 1 with the same binding number, so the two never collide in WGSL.
SAMPLER_MAPPING = ' '.join(f'0,{b}:1,{b}' for b in range(64))


def translate(tint, spv, wgsl, glsl_tool=None, glsl=None, stage=None):
    if glsl_tool:
        prepared = wgsl[:-5] + '.webgpu.spv'
        r = subprocess.run([glsl_tool, stage, glsl, prepared], capture_output=True, text=True, timeout=120)
        if r.returncode != 0:
            msg = (r.stderr or r.stdout).strip().splitlines()
            return False, 'glslang: ' + (next((l for l in msg if 'ERROR' in l or 'error' in l), msg[0] if msg else 'failed'))[:300]
        spv = prepared
    try:
        r = subprocess.run([tint, '--format', 'wgsl', '--allow-non-uniform-derivatives', 'true',
                            '--sampler-mapping', SAMPLER_MAPPING, '-o', wgsl, spv],
                           capture_output=True, text=True, timeout=120)
    except subprocess.TimeoutExpired:
        return False, 'timeout'
    if r.returncode == 0 and os.path.exists(wgsl):
        return True, ''
    msg = (r.stderr or r.stdout).strip().splitlines()
    first = next((l for l in msg if 'error' in l.lower()), msg[0] if msg else 'tint failed')
    return False, first


# Tint's SPIR-V reader applies --sampler-mapping only to some split samplers (observed on Dawn main 2026-12:
# usually the first; the rest get free group 0 bindings). The engine contract is fixed (texture slot K at
# group 0 binding 8+K, its sampler at group 1 binding 8+K), so split samplers named tex<K>_sampler are moved
# there after translation.
SAMPLER_DECL = re.compile(r'@group\((\d+)u?\)\s*@binding\((\d+)u?\)(\s*var\s+tex(\d+)_sampler\s*:\s*sampler(?:_comparison)?\s*;)')


BINDING_DECL = re.compile(r'^@group\(\d+u?\) @binding\(\d+u?\) var(?:<[^>]*>)? (\w+) :[^\n]*\n', re.M)


def drop_unused_bindings(text):
    # Tint keeps every module-scope resource glslang declared, even ones the entry point never reads.
    # WebGPU counts only the bindings in the layout we build, so a declared-but-unused texture would
    # push big programs (terrain: 18 declared, 12 used) over the 16 textures/samplers per stage limit.
    # A binding whose name occurs only in its own declaration is dead: drop the line.
    return BINDING_DECL.sub(lambda m: m.group(0) if len(re.findall(r'\b%s\b' % m.group(1), text)) > 1 else '',
                            text)


def fix_samplers(wgsl):
    text = open(wgsl).read()
    fixed = SAMPLER_DECL.sub(lambda m: f'@group(1) @binding({8 + int(m.group(4))}){m.group(3)}', text)
    fixed = drop_unused_bindings(fixed)
    if fixed != text:
        with open(wgsl, 'w') as fh:
            fh.write(fixed)


def minify(tint_bin, wgsl):
    # <name>.min.wgsl next to the readable module: Tint re-parses the fixed WGSL and writes it without
    # whitespace and with short names (entry points and @group/@binding numbers are kept); wgsl_pack.py
    # packs it when present (about a third smaller). Failing that, the readable module is packed.
    out = wgsl[:-5] + '.min.wgsl'
    try:
        r = subprocess.run([tint_bin, '--format', 'wgsl', '--minify', 'true', '-o', out, wgsl],
                           capture_output=True, text=True, timeout=120)
    except subprocess.TimeoutExpired:
        r = None
    if (r is None or r.returncode != 0) and os.path.exists(out):
        os.remove(out)


def tint(tint_bin, spv, wgsl):
    try:
        r = subprocess.run([tint_bin, '--format', 'wgsl', '--allow-non-uniform-derivatives', 'true',
                            '--sampler-mapping', SAMPLER_MAPPING, '-o', wgsl, spv],
                           capture_output=True, text=True, timeout=120)
    except subprocess.TimeoutExpired:
        return False, 'timeout'
    if r.returncode == 0 and os.path.exists(wgsl):
        fix_samplers(wgsl)
        minify(tint_bin, wgsl)
        return True, ''
    msg = (r.stderr or r.stdout).strip().splitlines()
    return False, next((l for l in msg if 'error' in l.lower()), msg[0] if msg else 'tint failed')


def translate_pair(tint_bin, glsl_tool, corpus, out, pair):
    vh, fh = pair.split('-')
    vs, fs = os.path.join(corpus, vh + '.vert.glsl'), os.path.join(corpus, fh + '.frag.glsl')
    if not (os.path.exists(vs) and os.path.exists(fs)):
        return False, 'pair: stage GLSL missing from corpus'
    base = os.path.join(out, pair)
    r = subprocess.run([glsl_tool, 'pair', vs, fs, base + '.vert.webgpu.spv', base + '.frag.webgpu.spv'],
                       capture_output=True, text=True, timeout=120)
    if r.returncode != 0:
        msg = (r.stderr or r.stdout).strip().splitlines()
        return False, 'glslang: ' + (next((l for l in msg if 'ERROR' in l or 'error' in l), msg[0] if msg else 'failed'))[:300]
    for st in ('vert', 'frag'):
        ok, err = tint(tint_bin, base + f'.{st}.webgpu.spv', base + f'.{st}.wgsl')
        if not ok:
            return False, f'{st}: {err}'
    return True, ''


def error_class(msg):
    m = msg.lower()
    rules = [
        ('combined image sampler', r'sampledimage|sampled image|combined'),
        ('uniformity (derivatives / barriers in non-uniform flow)', r'uniform'),
        ('64-bit types', r'int64|float64|64-bit'),
        ('unsupported capability/extension', r'capability|extension'),
        ('storage/image format', r'format'),
        ('push constants', r'push.?constant'),
        ('atomics', r'atomic'),
        ('arrays/runtime arrays', r'array'),
    ]
    for name, rx in rules:
        if re.search(rx, m):
            return name
    return 'other'


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--corpus', required=True)
    ap.add_argument('--out', required=True)
    ap.add_argument('--tint', required=True)
    ap.add_argument('--jobs', type=int, default=os.cpu_count() or 2)
    ap.add_argument('--glsl-tool', help='aiverse_glsl_webgpu_spv: recompile each .glsl with the WebGPU prelude first')
    a = ap.parse_args()
    os.makedirs(a.out, exist_ok=True)
    spvs = sorted(f for f in os.listdir(a.corpus) if f.endswith('.spv'))
    pairs = sorted(f[:-5] for f in os.listdir(a.corpus) if f.endswith('.pair')) if a.glsl_tool else []
    jobs = {}
    with concurrent.futures.ThreadPoolExecutor(a.jobs) as ex:
        for pair in pairs:
            jobs[pair + '.pair'] = ex.submit(translate_pair, a.tint, a.glsl_tool, a.corpus, a.out, pair)
        for f in spvs:
            name = f[:-4]
            stage = name.rsplit('.', 1)[-1]
            if pairs and stage in ('vert', 'frag'):
                continue
            jobs[name] = ex.submit(translate, a.tint, os.path.join(a.corpus, f),
                                   os.path.join(a.out, name + '.wgsl'),
                                   a.glsl_tool if stage != 'rq' else None,
                                   os.path.join(a.corpus, name + '.glsl'), stage)
    if not jobs:
        sys.exit('no programs in corpus (.spv files or, with --glsl-tool, .pair markers)')
    report = {'shaders': {}, 'summary': {}}
    by_stage = collections.defaultdict(lambda: [0, 0])
    classes = collections.Counter()
    for name, fut in sorted(jobs.items()):
        ok, err = fut.result()
        stage = name.rsplit('.', 1)[-1]
        by_stage[stage][1] += 1
        by_stage[stage][0] += ok
        entry = {'stage': stage, 'tint': ok}
        if not ok:
            entry['error'] = err
            entry['class'] = error_class(err)
            classes[entry['class']] += 1
        report['shaders'][name] = entry
    non_rq = [(s, v) for s, v in by_stage.items() if s != 'rq']
    ok = sum(v[0] for _, v in non_rq)
    total = sum(v[1] for _, v in non_rq)
    report['summary'] = {
        'by_stage': {s: {'ok': v[0], 'total': v[1]} for s, v in sorted(by_stage.items())},
        'tint_ok': ok, 'tint_total': total,
        'tint_pct': round(100.0 * ok / total, 1) if total else 0.0,
        'failure_classes': dict(classes.most_common()),
    }
    with open(os.path.join(a.out, 'report.json'), 'w') as fh:
        json.dump(report, fh, indent=1)
    print(json.dumps(report['summary'], indent=1))


if __name__ == '__main__':
    main()
