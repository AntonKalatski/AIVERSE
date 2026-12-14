#!/usr/bin/env python3
"""Compare SYNAPSE with onnxruntime on any ONNX model (one that is not in the repository too, e.g. a speech voice).

    python3 tools/neural/compare_with_onnxruntime.py --model voice.onnx --binary $BUILD_ROOT/aiverse_neural_tests \
        --input input=int64:1,64:random:10:60 --input input_lengths=int64:1:64 --input scales=float:3:0,1,0

--input name=dtype:shape:values, shape as comma-separated dims, values either a comma-separated list (repeated to
fill) or random:lo:hi (fixed seed). Runs onnxruntime (single thread), writes the reference in the fixture format of
tools/neural/make_fixtures.py to a temporary file and runs `aiverse_neural_tests --compare` on it: prints run times,
max error and SNR per output; exit code 0 when every output has SNR >= 60 dB.
Requires: pip install onnxruntime numpy.
"""
import argparse
import os
import struct
import subprocess
import sys
import tempfile
import time

import numpy as np
import onnxruntime as ort


def parse_input(spec, rng):
    name, rest = spec.split('=', 1)
    dtype, shape, values = rest.split(':', 2)
    shape = [int(d) for d in shape.split(',') if d]
    count = int(np.prod(shape)) if shape else 1
    if values.startswith('random:'):
        _, lo, hi = values.split(':')
        arr = rng.integers(int(lo), int(hi), size=count) if dtype.startswith('int') else rng.uniform(float(lo), float(hi), size=count)
    else:
        vals = [float(v) for v in values.split(',')]
        arr = np.resize(np.array(vals), count)
    return name, arr.astype(np.int64 if dtype == 'int64' else np.int32 if dtype == 'int32' else np.float32).reshape(shape)


def write_ref(path, inputs, outputs):
    items = [(0, k, np.asarray(v)) for k, v in inputs.items()] + [(1, k, np.asarray(v)) for k, v in outputs.items()]
    with open(path, 'wb') as f:
        f.write(struct.pack('<I', len(items)))
        for kind, name, arr in items:
            nb = name.encode()
            f.write(struct.pack('<II', kind, len(nb)) + nb)
            f.write(struct.pack('<I', arr.ndim))
            for d in arr.shape:
                f.write(struct.pack('<q', d))
            f.write(arr.astype(np.float32).tobytes())


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--model', required=True)
    ap.add_argument('--binary', required=True, help='aiverse_neural_tests executable')
    ap.add_argument('--input', action='append', default=[])
    args = ap.parse_args()
    rng = np.random.default_rng(1)
    inputs = dict(parse_input(s, rng) for s in args.input)
    so = ort.SessionOptions()
    so.intra_op_num_threads = 1
    sess = ort.InferenceSession(args.model, so, providers=['CPUExecutionProvider'])
    names = [o.name for o in sess.get_outputs()]
    t = time.time()
    res = sess.run(names, inputs)
    print(f'onnxruntime (1 thread): {time.time() - t:.3f} s')
    with tempfile.TemporaryDirectory() as tmp:
        ref = os.path.join(tmp, 'model.ref')
        write_ref(ref, inputs, dict(zip(names, res)))
        return subprocess.call([args.binary, '--compare', args.model, ref])


if __name__ == '__main__':
    sys.exit(main())
