#!/usr/bin/env python3
"""Copy the weights of a Kokoro fine-tune into the graph of the reference Kokoro-82M ONNX export.

  python3 tools/speech/kokoro_graph.py <reference.onnx> <finetune.onnx> <out.onnx>

Some Kokoro fine-tunes (e.g. Russian ones) are exported with Loop / If / TopK / sequence operators that SYNAPSE does not
run. The network is the same, so its weights can go into the graph of the onnx-community/Kokoro-82M-v1.0-ONNX fp32
export (STFT, Atan and plain operators only). Weights are matched by name (prefixes encoder. / decoder.decoder. /
kmodel. dropped), anonymous ones (onnx::MatMul_1234, folded LSTM / Conv weights) by the node that consumes them
(node names normalized the same way, Identity aliases followed), and constant-folded reciprocals of Snake alphas are
recomputed. Prints what stayed unmatched (only constants such as the STFT basis are expected). Check the result with
onnxruntime: same durations as the fine-tune's own export, waveform correlation about 0.9 (the decoder's source
differs run to run in PyTorch too).
Requires: pip install onnx numpy. Editor-time tool: models are not part of the repository.
"""
import sys

import numpy as np
import onnx
from onnx import numpy_helper


def node_key(name):
    for prefix, repl in (('/encoder/predictor/', '/'), ('/encoder/', '/'), ('/decoder/decoder/', '/decoder/'),
                         ('/kmodel/predictor/', '/'), ('/kmodel/', '/'), ('/predictor/', '/')):
        if name.startswith(prefix):
            return repl + name[len(prefix):]
    return name


def weight_key(name):
    for prefix in ('encoder.predictor.', 'encoder.', 'decoder.decoder.', 'kmodel.predictor.', 'kmodel.decoder.', 'kmodel.', 'decoder.'):
        if name.startswith(prefix):
            return name[len(prefix):]
    return name


def uses(model, init):
    first = {}
    alias = {n.output[0]: n.input[0] for n in model.graph.node if n.op_type == 'Identity' and n.input[0] in init}
    for n in model.graph.node:
        if n.op_type == 'Identity' and n.input[0] in init:
            continue
        for k, x in enumerate(n.input):
            x = alias.get(x, x)
            if x in init:
                first.setdefault(x, (node_key(n.name), n.op_type, k))
    return first


def main():
    if len(sys.argv) != 4:
        print(__doc__)
        return 2
    ref, tune = onnx.load(sys.argv[1]), onnx.load(sys.argv[2])
    ia = {i.name: i for i in ref.graph.initializer}
    ib = {i.name: i for i in tune.graph.initializer}
    A = {n: numpy_helper.to_array(i) for n, i in ia.items()}
    B = {n: numpy_helper.to_array(i) for n, i in ib.items()}
    ua, ub = uses(ref, ia), uses(tune, ib)
    by_use = {v: k for k, v in ub.items()}
    by_name = {weight_key(n): n for n in ib if not n.startswith('onnx::') and not n.startswith('/')}
    mapped, missing = {}, []
    for n in ia:
        if A[n].size <= 64:
            continue
        y = None
        if not n.startswith('onnx::') and not n.startswith('/') and weight_key(n) in by_name:
            y = by_name[weight_key(n)]
        elif n in ua and ua[n] in by_use:
            y = by_use[ua[n]]
        if y is not None and B[y].shape == A[n].shape:
            mapped[n] = B[y]
        else:
            missing.append(n)
    alphas = [n for n in ia if 'alpha' in n]
    for n in list(missing):
        if 'Reciprocal' not in n:
            continue
        for al in alphas:
            if al in mapped and A[al].shape == A[n].shape and np.allclose(1 / A[al], A[n], rtol=1e-6):
                mapped[n] = 1 / mapped[al]
                missing.remove(n)
                break
    total = sum(v.size for v in A.values())
    print(f'copied {sum(v.size for v in mapped.values())} of {total} weights; unmatched: {[(n, A[n].shape) for n in missing]}')
    for n, v in mapped.items():
        ia[n].CopyFrom(numpy_helper.from_array(v.astype(A[n].dtype), n))
    onnx.save(ref, sys.argv[3])
    return 0


if __name__ == '__main__':
    sys.exit(main())
