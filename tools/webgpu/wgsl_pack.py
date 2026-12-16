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
import re
import sys
import tempfile


def read_base(path):
    """Load format 2 as emitted by this tool. Validate references before adding programs."""
    modules, programs = [], {}
    with open(path, 'rb') as src:
        if src.readline() != b'AIVERSE-WGSL 2\n':
            raise ValueError('expected a format 2 WGSL base pack')
        for line in src:
            if re.fullmatch(rb'M [0-9]+\n', line):
                size = int(line[2:])
                if not 0 < size <= os.fstat(src.fileno()).st_size - src.tell():
                    raise ValueError('invalid base module length')
                modules.append(src.read(size))
                continue
            if not re.fullmatch(rb'(?:P [\da-f]{16} [\da-f]{16} \d+ \d+|C [\da-f]{16} \d+)\n', line):
                raise ValueError('invalid base program')
            fields = line.split()
            n = 3 if fields[0] == b'P' else 2
            key = tuple(fields[:n])
            ids = tuple(map(int, fields[n:]))
            if key in programs or max(ids) >= len(modules):
                raise ValueError('duplicate key or unknown module in base pack')
            programs[key] = ids
    if not programs:
        raise ValueError('empty base pack')
    return modules, programs


def write_pack(path, data):
    # The output may also be the base. Replace only after a complete write.
    directory = os.path.dirname(os.path.abspath(path))
    with tempfile.NamedTemporaryFile(dir=directory, delete=False) as tmp:
        try:
            tmp.write(data)
            tmp.close()
            if os.path.isfile(path):
                os.chmod(tmp.name, os.stat(path).st_mode & 0o777)
            os.replace(tmp.name, path)
        finally:
            if os.path.exists(tmp.name):
                os.unlink(tmp.name)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--wgsl', required=True, help='wgsl_corpus.py output directory (report.json + .wgsl files)')
    ap.add_argument('--out', required=True)
    ap.add_argument('--base-pack', help='extend a format 2 pack with a translated compute corpus')
    a = ap.parse_args()
    with open(os.path.join(a.wgsl, 'report.json')) as src:
        report = json.load(src)
    modules, programs = read_base(a.base_pack) if a.base_pack else ([], {})
    index = {text: i for i, text in enumerate(modules)}
    records = [b' '.join((*key, *(str(i).encode() for i in ids))) + b'\n'
               for key, ids in programs.items()]
    pairs = comps = 0

    def module(path):
        small = path[:-5] + '.min.wgsl'   # wgsl_corpus.py writes a minified copy next to each module
        with open(small if os.path.exists(small) else path, 'rb') as src:
            text = src.read()
        if not text:
            sys.exit('empty WGSL module')
        if text not in index:
            index[text] = len(modules)
            modules.append(text)
        return index[text]

    for name, e in sorted(report['shaders'].items()):
        if a.base_pack and (e['stage'] != 'comp' or not re.fullmatch(r'[0-9a-f]{16}\.comp', name)):
            sys.exit('--base-pack requires a compute-only corpus with canonical shader keys')
        if not e.get('tint') or e.get('browser') is False:
            if a.base_pack:
                sys.exit('incomplete compute translation: ' + name)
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
            mid = module(os.path.join(a.wgsl, name + '.wgsl'))
            key = (b'C', h.encode())
            if key in programs:
                if modules[programs[key][0]] != modules[mid]:
                    sys.exit('conflicting translation for compute key ' + h)
            else:
                records.append(f'C {h} {mid}\n'.encode())
            comps += 1
    parts = [b'AIVERSE-WGSL 2\n'] + [f'M {len(m)}\n'.encode() + m for m in modules] + records
    if not pairs and not comps:
        sys.exit('nothing to pack: run wgsl_corpus.py with --glsl-tool on a corpus with .pair markers')
    data = b''.join(parts)
    if a.base_pack:
        write_pack(a.out, data)
        print(f'Extended pack: {len(records)} programs, {len(modules)} modules, {len(data)} bytes')
        return
    with open(a.out, 'wb') as fh:
        fh.write(data)
    print(f'{a.out}: {pairs} graphics programs, {comps} compute, {len(modules)} modules, {len(data)} bytes')


if __name__ == '__main__':
    try:
        main()
    except (OSError, ValueError) as err:
        sys.exit(str(err))
