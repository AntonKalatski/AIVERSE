#!/usr/bin/env python3
"""Pack translated WGSL for the WebGPU web backend (docs/webgpu.md, stage W2).

Input: the --out directory of tools/webgpu/wgsl_corpus.py (run with --glsl-tool on a corpus with .pair
markers). Output: one pack file the runtime loads (engine/gfx/webgpu/WgslPack.h):

    AIVERSE-WGSL 1\\n
    P <vertex fnv> <fragment fnv> <vertex bytes> <fragment bytes>\\n<vertex WGSL><fragment WGSL>
    C <compute fnv> <bytes>\\n<compute WGSL>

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
    parts = [b'AIVERSE-WGSL 1\n']
    pairs = comps = 0
    for name, e in sorted(report['shaders'].items()):
        if not e.get('tint') or e.get('browser') is False:
            continue
        if e['stage'] == 'pair':
            pair = name[:-5]
            vh, fh = pair.split('-')
            v = open(os.path.join(a.wgsl, pair + '.vert.wgsl'), 'rb').read()
            f = open(os.path.join(a.wgsl, pair + '.frag.wgsl'), 'rb').read()
            parts.append(f'P {vh} {fh} {len(v)} {len(f)}\n'.encode() + v + f)
            pairs += 1
        elif e['stage'] == 'comp':
            h = name.split('.')[0]
            c = open(os.path.join(a.wgsl, name + '.wgsl'), 'rb').read()
            parts.append(f'C {h} {len(c)}\n'.encode() + c)
            comps += 1
    if not pairs and not comps:
        sys.exit('nothing to pack: run wgsl_corpus.py with --glsl-tool on a corpus with .pair markers')
    data = b''.join(parts)
    with open(a.out, 'wb') as fh:
        fh.write(data)
    print(f'{a.out}: {pairs} graphics programs, {comps} compute, {len(data)} bytes')


if __name__ == '__main__':
    main()
