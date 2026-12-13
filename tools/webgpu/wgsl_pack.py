#!/usr/bin/env python3
"""Pack translated WGSL for the WebGPU web backend (docs/webgpu.md, stage W2).

Input: the --out directory of tools/webgpu/wgsl_corpus.py (run with --glsl-tool on a corpus with .pair
markers). Output: one pack file the runtime loads (engine/gfx/webgpu/WgslPack.h):

    AIVERSE-WGSL 2\\n
    M <bytes>\\n<WGSL>                                  stage module, numbered from 0; identical texts stored once
    P <vertex fnv> <fragment fnv> <vertex module> <fragment module>\\n
    C <compute fnv> <module>\\n

Keys are FNV-1a 64 (hex) of the final Vulkan GLSL of each stage (vk::glslTextHash), which the runtime
computes from the same bodies with vk::translateGlsl. Only programs the report marks as translated are packed.

    python3 tools/webgpu/wgsl_pack.py --wgsl $OUT --out $BUILD/shaders.wgslpack
"""
import argparse
import json
import os
import sys


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--wgsl', required=True, help='wgsl_corpus.py output directory (report.json + .wgsl files)')
    ap.add_argument('--out', required=True)
    a = ap.parse_args()
    report = json.load(open(os.path.join(a.wgsl, 'report.json')))
    modules, index, records = [], {}, []
    pairs = comps = 0

    def module(path):
        small = path[:-5] + '.min.wgsl'   # wgsl_corpus.py writes a minified copy next to each module
        text = open(small if os.path.exists(small) else path, 'rb').read()
        if text not in index:
            index[text] = len(modules)
            modules.append(text)
        return index[text]

    for name, e in sorted(report['shaders'].items()):
        if not e.get('tint') or e.get('browser') is False:
            continue
        if e['stage'] == 'pair':
            pair = name[:-5]
            vh, fh = pair.split('-')
            vm = module(os.path.join(a.wgsl, pair + '.vert.wgsl'))
            fm = module(os.path.join(a.wgsl, pair + '.frag.wgsl'))
            records.append(f'P {vh} {fh} {vm} {fm}\n'.encode())
            pairs += 1
        elif e['stage'] == 'comp':
            h = name.split('.')[0]
            records.append(f'C {h} {module(os.path.join(a.wgsl, name + ".wgsl"))}\n'.encode())
            comps += 1
    parts = [b'AIVERSE-WGSL 2\n'] + [f'M {len(m)}\n'.encode() + m for m in modules] + records
    if not pairs and not comps:
        sys.exit('nothing to pack: run wgsl_corpus.py with --glsl-tool on a corpus with .pair markers')
    data = b''.join(parts)
    with open(a.out, 'wb') as fh:
        fh.write(data)
    print(f'{a.out}: {pairs} graphics programs, {comps} compute, {len(modules)} modules, {len(data)} bytes')


if __name__ == '__main__':
    main()
