#!/usr/bin/env python3
"""WebGPU shader preparation contract (stage W0, docs/webgpu.md).

Runs aiverse_glsl_webgpu_spv on a fixture that uses every rewritten construct and checks the SPIR-V
holds none of the instructions Tint's WGSL writer rejects, no PushConstant storage class, and no
non-finite float constant. CPU only; needs no GPU, browser or Tint.

    python3 tests/webgpu/check_webgpu_prepare.py <aiverse_glsl_webgpu_spv> <fixture.comp.glsl>
"""
import os
import struct
import subprocess
import sys
import tempfile

REJECTED = {156: 'OpIsNan', 157: 'OpIsInf', 149: 'OpIAddCarry', 150: 'OpISubBorrow',
            151: 'OpUMulExtended', 152: 'OpSMulExtended', 225: 'OpMemoryBarrier'}
OP_VARIABLE, OP_CONSTANT, OP_TYPE_FLOAT = 59, 43, 22
STORAGE_PUSH_CONSTANT = 9


def main():
    tool, fixture = sys.argv[1], sys.argv[2]
    with tempfile.TemporaryDirectory() as tmp:
        out = os.path.join(tmp, 'out.spv')
        r = subprocess.run([tool, 'comp', fixture, out], capture_output=True, text=True)
        if r.returncode != 0:
            print('FAIL: tool failed:', r.stderr.strip()[:2000])
            return 1
        data = open(out, 'rb').read()
    words = struct.unpack('<%dI' % (len(data) // 4), data)
    if words[0] != 0x07230203:
        print('FAIL: not SPIR-V')
        return 1
    errors, floats, i = [], set(), 5
    while i < len(words):
        count, op = words[i] >> 16, words[i] & 0xffff
        if count == 0:
            errors.append('zero-length instruction')
            break
        if op in REJECTED:
            errors.append(REJECTED[op])
        if op == OP_TYPE_FLOAT and words[i + 2] == 32:
            floats.add(words[i + 1])
        if op == OP_VARIABLE and words[i + 3] == STORAGE_PUSH_CONSTANT:
            errors.append('PushConstant variable')
        if op == OP_CONSTANT and words[i + 1] in floats and (words[i + 3] & 0x7f800000) == 0x7f800000:
            errors.append('non-finite float constant 0x%08x' % words[i + 3])
        i += count
    if errors:
        print('FAIL:', ', '.join(sorted(set(errors))))
        return 1
    print('PASS: webgpu preparation removed every rejected construct (%d words)' % len(words))
    return 0


if __name__ == '__main__':
    sys.exit(main())
