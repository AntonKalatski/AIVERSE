#!/usr/bin/env python3
"""SYNAPSE parity fixtures: small ONNX models with inputs and onnxruntime reference outputs.

Writes tests/neural/fixtures/<case>.onnx and <case>.ref. The .ref format (little endian):
  u32 count, then per tensor: u32 kind (0 input, 1 output), u32 name length, name bytes, u32 rank, i64 dims[rank],
  f32 values[prod(dims)] (integer tensors are stored as float).
Requires: pip install onnx onnxruntime numpy. Deterministic (fixed seeds); rerun only when cases change.
"""
import os
import struct
import sys

import numpy as np
import onnx
from onnx import TensorProto, helper, numpy_helper
import onnxruntime as ort

OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'tests', 'neural', 'fixtures')
rng = np.random.default_rng(1234)


def f32(*shape, lo=-1.0, hi=1.0):
    return rng.uniform(lo, hi, size=shape).astype(np.float32)


def vi(name, arr_or_shape, t=TensorProto.FLOAT):
    shape = list(arr_or_shape.shape) if hasattr(arr_or_shape, 'shape') else list(arr_or_shape)
    return helper.make_tensor_value_info(name, t, shape)


def init(name, arr):
    return numpy_helper.from_array(arr, name)


def save(case, nodes, inputs, outputs, inits=(), opset=17, out_types=None):
    """inputs: dict name -> array; outputs: list of names."""
    in_vis = [vi(k, v, TensorProto.INT64 if v.dtype == np.int64 else TensorProto.FLOAT) for k, v in inputs.items()]
    out_vis = [helper.make_tensor_value_info(o, (out_types or {}).get(o, TensorProto.FLOAT), None) for o in outputs]
    g = helper.make_graph(nodes, case, in_vis, out_vis, list(inits))
    m = helper.make_model(g, opset_imports=[helper.make_opsetid('', opset)], producer_name='synapse-fixtures')
    m.ir_version = 8
    # onnx.checker is skipped: output shapes are left open on purpose; onnxruntime validates the model below.
    sess = ort.InferenceSession(m.SerializeToString(), providers=['CPUExecutionProvider'])
    res = sess.run(outputs, inputs)
    with open(os.path.join(OUT, case + '.onnx'), 'wb') as f:
        f.write(m.SerializeToString())
    with open(os.path.join(OUT, case + '.ref'), 'wb') as f:
        items = [(0, k, np.asarray(v)) for k, v in inputs.items()] + [(1, o, np.asarray(r)) for o, r in zip(outputs, res)]
        f.write(struct.pack('<I', len(items)))
        for kind, name, arr in items:
            nb = name.encode()
            f.write(struct.pack('<II', kind, len(nb)) + nb)
            f.write(struct.pack('<I', arr.ndim))
            for d in arr.shape:
                f.write(struct.pack('<q', d))
            f.write(arr.astype(np.float32).tobytes())
    print(case, [r.shape for r in res])


def N(op, ins, outs, **kw):
    return helper.make_node(op, ins, outs, **kw)


def main():
    os.makedirs(OUT, exist_ok=True)
    # 1. MLP policy: Gemm + Relu + Gemm + Softmax (batch 4)
    x = f32(4, 16)
    save('mlp_policy', [N('Gemm', ['x', 'w1', 'b1'], ['h'], transB=1), N('Relu', ['h'], ['hr']),
                        N('Gemm', ['hr', 'w2', 'b2'], ['logits']), N('Softmax', ['logits'], ['p'], axis=1),
                        N('ArgMax', ['logits'], ['a'], axis=1, keepdims=0)],
         {'x': x}, ['p', 'a', 'logits'], [init('w1', f32(32, 16)), init('b1', f32(32)), init('w2', f32(32, 6)), init('b2', f32(6))],
         out_types={'a': TensorProto.INT64})
    # 2. small CNN: Conv+BN+Relu, depthwise conv + PRelu, MaxPool, HardSwish, GlobalAveragePool, Flatten, Gemm
    x = f32(2, 3, 16, 16)
    save('cnn_pose', [
        N('Conv', ['x', 'cw', 'cb'], ['c1'], kernel_shape=[3, 3], pads=[1, 1, 1, 1], strides=[2, 2]),
        N('BatchNormalization', ['c1', 'bs', 'bb', 'bm', 'bv'], ['b1'], epsilon=1e-3),
        N('Relu', ['b1'], ['r1']),
        N('Conv', ['r1', 'dw'], ['d1'], kernel_shape=[3, 3], pads=[1, 1, 1, 1], group=8),
        N('PRelu', ['d1', 'slope'], ['p1']),
        N('MaxPool', ['p1'], ['m1'], kernel_shape=[2, 2], strides=[2, 2]),
        N('HardSwish', ['m1'], ['h1']),
        N('GlobalAveragePool', ['h1'], ['g1']),
        N('Flatten', ['g1'], ['f1']),
        N('Gemm', ['f1', 'fw'], ['y'], transB=1)],
        {'x': x}, ['y', 'm1'],
        [init('cw', f32(8, 3, 3, 3)), init('cb', f32(8)), init('bs', f32(8, lo=0.5, hi=1.5)), init('bb', f32(8)),
         init('bm', f32(8)), init('bv', f32(8, lo=0.5, hi=1.0)), init('dw', f32(8, 1, 3, 3)), init('slope', f32(8, 1, 1)),
         init('fw', f32(5, 8))])
    # 3. 1-D conv stack (speech-like): Conv1d dilated, Tanh, ConvTranspose1d stride 2, LeakyRelu
    x = f32(1, 4, 20)
    save('conv1d_vocoder', [
        N('Conv', ['x', 'w1', 'b1'], ['c1'], kernel_shape=[3], pads=[2, 2], dilations=[2]),
        N('Tanh', ['c1'], ['t1']),
        N('ConvTranspose', ['t1', 'w2', 'b2'], ['u1'], kernel_shape=[4], strides=[2], pads=[1, 1]),
        N('LeakyRelu', ['u1'], ['y'], alpha=0.2)],
        {'x': x}, ['y'], [init('w1', f32(6, 4, 3)), init('b1', f32(6)), init('w2', f32(6, 3, 4)), init('b2', f32(3))])
    # 4. transformer block bits: MatMul batched, LayerNorm, Gelu, Softmax on last axis, Transpose, Reshape, Split, Concat
    x = f32(2, 5, 8)
    save('attention_block', [
        N('LayerNormalization', ['x', 'g', 'bt'], ['ln'], axis=-1, epsilon=1e-5),
        N('MatMul', ['ln', 'wqkv'], ['qkv']),
        N('Split', ['qkv', 'split'], ['q', 'k', 'v'], axis=2),
        N('Transpose', ['k'], ['kt'], perm=[0, 2, 1]),
        N('MatMul', ['q', 'kt'], ['s']),
        N('Mul', ['s', 'scale'], ['ss']),
        N('Softmax', ['ss'], ['a'], axis=-1),
        N('MatMul', ['a', 'v'], ['o']),
        N('Gelu', ['o'], ['ge']),
        N('Concat', ['ge', 'x'], ['cat'], axis=2),
        N('Shape', ['cat'], ['shp']),
        N('Gather', ['shp', 'zero'], ['bdim'], axis=0),
        N('Unsqueeze', ['bdim', 'ax0'], ['bdim1']),
        N('Concat', ['bdim1', 'minus1'], ['newshape'], axis=0),
        N('Reshape', ['cat', 'newshape'], ['y'])],
        {'x': x}, ['y', 'a'],
        [init('g', f32(8, lo=0.5, hi=1.5)), init('bt', f32(8)), init('wqkv', f32(8, 24)),
         init('split', np.array([8, 8, 8], np.int64)), init('scale', np.array(0.35, np.float32)),
         init('zero', np.array(0, np.int64)), init('ax0', np.array([0], np.int64)), init('minus1', np.array([-1], np.int64))],
        opset=20)
    # 5. image ops: Resize (linear half_pixel, nearest asymmetric), Pad reflect, DepthToSpace, Slice with step, Clip, AveragePool
    x = f32(1, 4, 6, 6)
    save('image_ops', [
        N('Resize', ['x', '', 'sc'], ['up'], mode='linear', coordinate_transformation_mode='half_pixel'),
        N('Resize', ['x', '', 'sc'], ['upn'], mode='nearest', coordinate_transformation_mode='asymmetric', nearest_mode='floor'),
        N('Pad', ['x', 'pads'], ['pd'], mode='reflect'),
        N('DepthToSpace', ['x'], ['ds'], blocksize=2, mode='DCR'),
        N('DepthToSpace', ['x'], ['dc'], blocksize=2, mode='CRD'),
        N('SpaceToDepth', ['x'], ['sd'], blocksize=2),
        N('Slice', ['x', 'st', 'en', 'axs', 'stp'], ['sl']),
        N('Clip', ['x', 'lo', 'hi'], ['cl']),
        N('AveragePool', ['x'], ['ap'], kernel_shape=[3, 3], pads=[1, 1, 1, 1], strides=[2, 2], count_include_pad=0),
        N('AveragePool', ['x'], ['api'], kernel_shape=[3, 3], pads=[1, 1, 1, 1], strides=[2, 2], count_include_pad=1, ceil_mode=1)],
        {'x': x}, ['up', 'upn', 'pd', 'ds', 'dc', 'sd', 'sl', 'cl', 'ap', 'api'],
        [init('sc', np.array([1, 1, 2, 2], np.float32)), init('pads', np.array([0, 0, 1, 2, 0, 0, 2, 1], np.int64)),
         init('st', np.array([5, 0], np.int64)), init('en', np.array([-7, 6], np.int64)), init('axs', np.array([2, 3], np.int64)),
         init('stp', np.array([-2, 2], np.int64)), init('lo', np.array(-0.3, np.float32)), init('hi', np.array(0.4, np.float32))])
    # 6. reductions and pointwise
    x = f32(3, 4, 5)
    y = f32(4, 1)
    save('reduce_pointwise', [
        N('ReduceMean', ['x', 'ax'], ['rm'], keepdims=1),
        N('ReduceMax', ['x'], ['rx'], keepdims=0),
        N('ReduceSum', ['x', 'ax2'], ['rs'], keepdims=0),
        N('ReduceL2', ['x', 'ax'], ['rl'], keepdims=0),
        N('ReduceLogSumExp', ['x', 'ax'], ['rlse'], keepdims=0),
        N('LogSoftmax', ['x'], ['ls'], axis=1),
        N('Sub', ['x', 'y'], ['d']),
        N('Pow', ['d', 'two'], ['pw']),
        N('Sigmoid', ['d'], ['sg']),
        N('Where', ['msk', 'd', 'y'], ['wh']),
        N('Erf', ['x'], ['er']),
        N('Exp', ['x'], ['ex']),
        N('Div', ['x', 'y'], ['dv']),
        N('Max', ['x', 'y', 'zero'], ['mx']),
        N('ArgMin', ['x'], ['am'], axis=2, keepdims=1),
        N('Expand', ['y', 'eshape'], ['ey']),
        N('Tile', ['y', 'reps'], ['ty']),
        N('Gelu', ['x'], ['gt'], approximate='tanh'),
        N('InstanceNormalization', ['x', 'isc', 'ib'], ['inorm'], epsilon=1e-5)],
        {'x': x, 'y': y}, ['rm', 'rx', 'rs', 'rl', 'rlse', 'ls', 'pw', 'sg', 'wh', 'er', 'ex', 'dv', 'mx', 'am', 'ey', 'ty', 'gt', 'inorm'],
        [init('ax', np.array([1], np.int64)), init('ax2', np.array([0, 2], np.int64)), init('two', np.array(2, np.float32)),
         init('msk', (rng.uniform(size=(3, 4, 5)) > 0.5)), init('zero', np.array(0, np.float32)),
         init('eshape', np.array([2, 4, 3], np.int64)), init('reps', np.array([2, 3], np.int64)),
         init('isc', f32(4, lo=0.5, hi=1.5)), init('ib', f32(4))],
        opset=20, out_types={'am': TensorProto.INT64})
    # 7. LSTM bidirectional + GRU
    x = f32(5, 2, 3)
    H = 4
    save('recurrent', [
        N('LSTM', ['x', 'lw', 'lr', 'lb', '', 'h0', 'c0'], ['ly', 'lh', 'lc'], hidden_size=H, direction='bidirectional'),
        N('GRU', ['x', 'gw', 'gr', 'gb'], ['gy', 'gh'], hidden_size=H, direction='reverse', linear_before_reset=0),
        N('GRU', ['x', 'gw', 'gr', 'gb'], ['gy1', 'gh1'], hidden_size=H, direction='forward', linear_before_reset=1)],
        {'x': x}, ['ly', 'lh', 'lc', 'gy', 'gh', 'gy1', 'gh1'],
        [init('lw', f32(2, 4 * H, 3)), init('lr', f32(2, 4 * H, H)), init('lb', f32(2, 8 * H)),
         init('h0', f32(2, 2, H)), init('c0', f32(2, 2, H)),
         init('gw', f32(1, 3 * H, 3)), init('gr', f32(1, 3 * H, H)), init('gb', f32(1, 6 * H))])
    # 8. fp16 weights + opset 11 legacy Softmax (flattening) + Squeeze/Unsqueeze attrs (opset 11)
    x = f32(2, 3, 4)
    w16 = f32(12, 5).astype(np.float16)
    save('legacy_fp16', [
        N('Softmax', ['x'], ['sm'], axis=1),
        N('Flatten', ['sm'], ['fl'], axis=1),
        N('Cast', ['w16'], ['w'], to=TensorProto.FLOAT),
        N('MatMul', ['fl', 'w'], ['mm']),
        N('Unsqueeze', ['mm'], ['us'], axes=[1]),
        N('Squeeze', ['us'], ['y'], axes=[1])],
        {'x': x}, ['y', 'sm'], [init('w16', w16)], opset=11)

    # 9. quantized (QOperator) model: QuantizeLinear -> QLinearConv (per-channel int8 w, int32 bias) -> MaxPool ->
    #    Flatten -> QLinearMatMul (per-column) -> sigmoid LUT via Gather -> DequantizeLinear; plus ArgMax on uint8.
    x = f32(2, 3, 8, 8)
    wq = rng.integers(-127, 128, size=(6, 3, 3, 3)).astype(np.int8)
    wsc = rng.uniform(0.002, 0.01, size=6).astype(np.float32)
    bq = rng.integers(-2000, 2000, size=6).astype(np.int32)
    mq = rng.integers(-127, 128, size=(6 * 4 * 4, 5)).astype(np.int8)
    msc = rng.uniform(0.002, 0.01, size=5).astype(np.float32)
    lut = np.clip(np.round(255.0 / (1.0 + np.exp(-(np.arange(256) - 128) / 16.0))), 0, 255).astype(np.uint8)
    save('quant_policy', [
        N('QuantizeLinear', ['x', 'xs', 'xz'], ['xq']),
        N('QLinearConv', ['xq', 'xs', 'xz', 'w', 'ws', 'wz', 'cs', 'cz', 'b'], ['c'], kernel_shape=[3, 3], pads=[1, 1, 1, 1]),
        N('MaxPool', ['c'], ['mp'], kernel_shape=[2, 2], strides=[2, 2]),
        N('Flatten', ['mp'], ['fl']),
        N('QLinearMatMul', ['fl', 'cs', 'cz', 'm', 'ms', 'mz', 'ys', 'yz'], ['yq']),
        N('Cast', ['yq'], ['yi'], to=TensorProto.INT64),
        N('Gather', ['lut', 'yi'], ['sq'], axis=0),
        N('DequantizeLinear', ['sq', 'ss', 'sz'], ['sig']),
        N('DequantizeLinear', ['yq', 'ys', 'yz'], ['logits']),
        N('ArgMax', ['yq'], ['act'], axis=1, keepdims=0)],
        {'x': x}, ['yq', 'logits', 'sig', 'act', 'c'],
        [init('xs', np.array(1 / 127.0, np.float32)), init('xz', np.array(128, np.uint8)),
         init('w', wq), init('ws', wsc), init('wz', np.zeros(6, np.int8)), init('cs', np.array(0.03, np.float32)),
         init('cz', np.array(100, np.uint8)), init('b', bq), init('m', mq), init('ms', msc), init('mz', np.zeros(5, np.int8)),
         init('ys', np.array(0.2, np.float32)), init('yz', np.array(128, np.uint8)), init('lut', lut),
         init('ss', np.array(1 / 255.0, np.float32)), init('sz', np.array(0, np.uint8))],
        opset=13, out_types={'yq': TensorProto.UINT8, 'act': TensorProto.INT64, 'c': TensorProto.UINT8})

    # 10. index and scan operators of VITS-style speech models (stage N8): GatherElements (negative indices),
    #     GatherND (batch_dims 0 and 1), ScatterND (none, add with duplicate rows), CumSum (all modes), NonZero of a
    #     constant mask feeding a run-time GatherND.
    x = f32(3, 4, 5)
    ge = rng.integers(-4, 4, size=(3, 2, 5)).astype(np.int64)
    gnd = np.array([[0, 1], [2, -1]], np.int64)
    gnd1 = rng.integers(0, 4, size=(3, 2, 1)).astype(np.int64)
    sci = np.array([[1, 2], [0, 3]], np.int64)
    upd = f32(2, 5)
    sca = np.array([[1], [0], [1]], np.int64)
    upa = f32(3, 4, 5)
    mask = rng.uniform(size=(3, 4)) > 0.6
    save('scatter_scan', [
        N('GatherElements', ['x', 'ge'], ['g_el'], axis=1),
        N('GatherND', ['x', 'gnd'], ['g_nd']),
        N('GatherND', ['x', 'gnd1'], ['g_nd1'], batch_dims=1),
        N('ScatterND', ['x', 'sci', 'upd'], ['sc']),
        N('ScatterND', ['x', 'sca', 'upa'], ['sc_add'], reduction='add'),
        N('CumSum', ['x', 'ax1'], ['cs']),
        N('CumSum', ['x', 'axm1'], ['cs_er'], exclusive=1, reverse=1),
        N('NonZero', ['mask'], ['nz']),
        N('Transpose', ['nz'], ['nzt'], perm=[1, 0]),
        N('GatherND', ['x', 'nzt'], ['g_mask'])],
        {'x': x, 'ge': ge, 'gnd1': gnd1, 'sci': sci, 'upd': upd, 'sca': sca, 'upa': upa},
        ['g_el', 'g_nd', 'g_nd1', 'sc', 'sc_add', 'cs', 'cs_er', 'g_mask'],
        [init('gnd', gnd), init('ax1', np.array(1, np.int64)), init('axm1', np.array(-1, np.int64)), init('mask', mask)],
        opset=18)

    # 11. data-dependent shapes (stage N8b), the length regulator of a duration-based speech model: frames per token
    #     = ceil(duration), output length T = their sum, Range(0, T) and a frame -> token index by comparing against
    #     the cumulative sum, gather of the token features; plus NonZero of a run-time mask feeding GatherND. The
    #     same model with two input sets (different T and non-zero counts): one session must plan twice.
    def length_regulator(case, dur, x):
        save(case, [
            N('Ceil', ['dur'], ['w']),
            N('CumSum', ['w', 'ax1'], ['cum']),
            N('ReduceMax', ['cum'], ['tmax'], keepdims=0),
            N('Cast', ['tmax'], ['T'], to=TensorProto.INT64),
            N('Range', ['zero_i', 'T', 'one_i'], ['r']),
            N('Cast', ['r'], ['rf'], to=TensorProto.FLOAT),
            N('Unsqueeze', ['rf', 'ax01'], ['rcol']),
            N('Unsqueeze', ['cum', 'ax1'], ['crow']),
            N('LessOrEqual', ['crow', 'rcol'], ['le']),
            N('Cast', ['le'], ['lef'], to=TensorProto.FLOAT),
            N('ReduceSum', ['lef', 'axm1'], ['tok'], keepdims=0),
            N('Cast', ['tok'], ['toki'], to=TensorProto.INT64),
            N('Unsqueeze', ['toki', 'ax1'], ['tok3']),
            N('Shape', ['x'], ['xs']),
            N('Gather', ['xs', 'one_i'], ['C']),
            N('Reshape', ['C', 'one_1'], ['C1']),
            N('Reshape', ['T', 'one_1'], ['T1']),
            N('Concat', ['one_1', 'C1', 'T1'], ['eshape'], axis=0),
            N('Expand', ['tok3', 'eshape'], ['tokx']),
            N('GatherElements', ['x', 'tokx'], ['y'], axis=2),
            N('Greater', ['x', 'zero_f'], ['pos']),
            N('NonZero', ['pos'], ['nz']),
            N('Transpose', ['nz'], ['nzt'], perm=[1, 0]),
            N('GatherND', ['x', 'nzt'], ['xp'])],
            {'dur': dur, 'x': x}, ['y', 'xp', 'cum'],
            [init('ax1', np.array([1], np.int64)), init('ax01', np.array([0, 2], np.int64)),
             init('axm1', np.array([-1], np.int64)), init('zero_i', np.array(0, np.int64)), init('one_i', np.array(1, np.int64)),
             init('one_1', np.array([1], np.int64)), init('zero_f', np.array(0, np.float32))],
            opset=17)
    length_regulator('dyn_len_a', f32(1, 6, lo=0.2, hi=3.0), f32(1, 4, 6))
    length_regulator('dyn_len_b', f32(1, 6, lo=1.2, hi=4.0), f32(1, 4, 6, lo=-0.3, hi=1.0))

    # 12. iSTFTNet front of Kokoro-style vocoders: onesided STFT with a Hann window (frame 20, hop 5) of a run-time
    #     signal, magnitude and a phase-like Atan of imag / (|real| + 1); a constant Cast to bool folded at plan time (two folded
    #     steps inside one node).
    sig = f32(2, 125)
    win = (0.5 - 0.5 * np.cos(2 * np.pi * np.arange(20) / 20)).astype(np.float32)
    save('stft_atan', [
        N('STFT', ['sig', 'hop', 'win', 'flen'], ['spec'], onesided=1),
        N('Gather', ['spec', 'i0'], ['re'], axis=3),
        N('Gather', ['spec', 'i1'], ['im'], axis=3),
        N('Mul', ['re', 're'], ['re2']),
        N('Mul', ['im', 'im'], ['im2']),
        N('Add', ['re2', 'im2'], ['pw']),
        N('Sqrt', ['pw'], ['mag']),
        N('Abs', ['re'], ['re_a']),
        N('Add', ['re_a', 'eps'], ['re_e']),
        N('Div', ['im', 're_e'], ['ratio']),
        N('Atan', ['ratio'], ['phase']),
        N('Cast', ['cmask'], ['cbool'], to=TensorProto.BOOL),
        N('Cast', ['cbool'], ['cmaskf'], to=TensorProto.FLOAT),
        N('Mul', ['phase', 'cmaskf'], ['phase_m'])],
        {'sig': sig}, ['spec', 'mag', 'phase_m'],
        [init('hop', np.array(5, np.int64)), init('win', win), init('flen', np.array(20, np.int64)),
         init('i0', np.array(0, np.int64)), init('i1', np.array(1, np.int64)), init('eps', np.array(1.0, np.float32)),
         init('cmask', np.array([0.0, 2.0, -1.0, 0.0, 3.0, 1.0, 0.0, 1.0, 1.0, 0.0, 1.0], np.float32))],
        opset=17)


if __name__ == '__main__':
    sys.exit(main())
