#!/usr/bin/env python3
"""SYNAPSE: train a policy from a SYNDS1 dataset and export it to ONNX (float and, optionally, quantized).

Behaviour cloning: a small MLP (observation -> hidden -> hidden -> action, ReLU) fitted to the recorded actions
with Adam on mean squared error (--discrete: cross entropy on the index of the largest recorded action). Needs numpy
and onnx; onnxruntime is optional and only used to check the exported models.

    python3 tools/neural/train_policy.py data.synds --out policy.onnx [--quantize policy_q.onnx]

--quantize writes the integer model the deterministic numeric mode runs (engine/neural/NeuralPolicy.h): input
QuantizeLinear, each dense layer as a 1x1 QLinearConv (int8 weights per output channel, int32 bias, ReLU fused
through the output range), output DequantizeLinear. Activation ranges come from the dataset (calibration set), so
record states the policy will see.
"""
import argparse
import sys

import numpy as np


def load_synds(path):
    raw = open(path, "rb").read()
    if raw[:8] != b"SYNDS1\0\0":
        sys.exit("not a SYNDS1 dataset")
    o, a = np.frombuffer(raw[8:16], "<u4")
    dt = np.dtype([("tick", "<u4"), ("entity", "<u4"), ("episode", "<u4"), ("reward", "<f4"),
                   ("obs", "<f4", (int(o),)), ("act", "<f4", (int(a),))])
    rows = np.frombuffer(raw[16:], dt)
    return rows["obs"].astype(np.float64), rows["act"].astype(np.float64)


def train(x, y, hidden, epochs, lr, seed, discrete):
    rng = np.random.default_rng(seed)
    sizes = [x.shape[1]] + hidden + [y.shape[1]]
    params = []
    for i in range(len(sizes) - 1):
        w = rng.normal(0, np.sqrt(2.0 / sizes[i]), (sizes[i], sizes[i + 1]))
        params += [w, np.zeros(sizes[i + 1])]
    m = [np.zeros_like(p) for p in params]
    v = [np.zeros_like(p) for p in params]
    labels = np.argmax(y, axis=1)
    step = 0
    batch = 256
    for epoch in range(epochs):
        order = rng.permutation(len(x))
        for s in range(0, len(x), batch):
            idx = order[s:s + batch]
            acts = [x[idx]]
            for i in range(0, len(params), 2):
                z = acts[-1] @ params[i] + params[i + 1]
                acts.append(np.maximum(z, 0) if i + 2 < len(params) else z)
            out = acts[-1]
            if discrete:
                e = np.exp(out - out.max(axis=1, keepdims=True))
                p = e / e.sum(axis=1, keepdims=True)
                p[np.arange(len(idx)), labels[idx]] -= 1
                g = p / len(idx)
            else:
                g = 2 * (out - y[idx]) / out.size
            grads = [None] * len(params)
            for i in range(len(params) - 2, -1, -2):
                grads[i] = acts[i // 2].T @ g
                grads[i + 1] = g.sum(axis=0)
                if i > 0:
                    g = (g @ params[i].T) * (acts[i // 2] > 0)
            step += 1
            for k in range(len(params)):
                m[k] = 0.9 * m[k] + 0.1 * grads[k]
                v[k] = 0.999 * v[k] + 0.001 * grads[k] ** 2
                params[k] -= lr * (m[k] / (1 - 0.9 ** step)) / (np.sqrt(v[k] / (1 - 0.999 ** step)) + 1e-8)
    return params


def forward(params, x, collect=None):
    h = x
    for i in range(0, len(params), 2):
        h = h @ params[i] + params[i + 1]
        if i + 2 < len(params):
            h = np.maximum(h, 0)
        if collect is not None:
            collect.append(h)
    return h


def export_float(params, obs, path):
    import onnx
    from onnx import TensorProto, helper, numpy_helper
    nodes, inits = [], []
    cur = "observation"
    for li, i in enumerate(range(0, len(params), 2)):
        inits += [numpy_helper.from_array(params[i].astype(np.float32), f"W{li}"),
                  numpy_helper.from_array(params[i + 1].astype(np.float32), f"B{li}")]
        last = i + 2 >= len(params)
        mm, add = f"mm{li}", ("action" if last else f"z{li}")
        nodes += [helper.make_node("MatMul", [cur, f"W{li}"], [mm]), helper.make_node("Add", [mm, f"B{li}"], [add])]
        cur = add
        if not last:
            nodes.append(helper.make_node("Relu", [add], [f"h{li}"]))
            cur = f"h{li}"
    act = params[-1].shape[0]
    g = helper.make_graph(nodes, "policy", [helper.make_tensor_value_info("observation", TensorProto.FLOAT, ["batch", obs])],
                          [helper.make_tensor_value_info("action", TensorProto.FLOAT, ["batch", act])], inits)
    model = helper.make_model(g, opset_imports=[helper.make_opsetid("", 17)], producer_name="aiverse-train-policy")
    model.ir_version = 8
    onnx.checker.check_model(model)
    onnx.save(model, path)


def export_quantized(params, x, path):
    import onnx
    from onnx import TensorProto, helper, numpy_helper
    acts = []
    forward(params, x, acts)
    obs, act = params[0].shape[0], params[-1].shape[0]

    def sym(maxabs):
        return np.float32(max(maxabs, 1e-6) / 127.0)

    s_in = sym(np.abs(x).max())
    nodes, inits = [], []
    f32 = lambda a, n: inits.append(numpy_helper.from_array(np.asarray(a, np.float32), n))
    i8 = lambda a, n: inits.append(numpy_helper.from_array(np.asarray(a, np.int8), n))
    f32(s_in, "s_in"); i8(0, "zp_in")
    inits.append(numpy_helper.from_array(np.array([-1, obs, 1, 1], np.int64), "shape4"))
    inits.append(numpy_helper.from_array(np.array([-1, act], np.int64), "shape2"))
    nodes += [helper.make_node("QuantizeLinear", ["observation", "s_in", "zp_in"], ["xq"]),
              helper.make_node("Reshape", ["xq", "shape4"], ["x4"])]
    cur, cur_s, cur_zp = "x4", s_in, "zp_in"
    for li, i in enumerate(range(0, len(params), 2)):
        w, b = params[i].T, params[i + 1]          # [out, in]
        last = i + 2 >= len(params)
        ws = np.maximum(np.abs(w).max(axis=1), 1e-8) / 127.0
        wq = np.clip(np.round(w / ws[:, None]), -127, 127).astype(np.int8)
        bq = np.round(b / (np.float64(cur_s) * ws)).astype(np.int32)
        if last:   # symmetric int8 output
            ys, yzp = sym(np.abs(acts[li]).max()), 0
        else:      # ReLU fused: [0, max] onto [-128, 127]
            ys, yzp = np.float32(max(acts[li].max(), 1e-6) / 255.0), -128
        i8(wq.reshape(w.shape[0], w.shape[1], 1, 1), f"W{li}")
        f32(ws, f"ws{li}"); i8(np.zeros(w.shape[0]), f"wzp{li}")
        inits.append(numpy_helper.from_array(bq, f"B{li}"))
        f32(ys, f"ys{li}"); i8(yzp, f"yzp{li}")
        out = f"q{li}"
        nodes.append(helper.make_node("QLinearConv", [cur, "s_in" if li == 0 else f"ys{li-1}", cur_zp, f"W{li}", f"ws{li}",
                                                      f"wzp{li}", f"ys{li}", f"yzp{li}", f"B{li}"], [out]))
        cur, cur_s, cur_zp = out, ys, f"yzp{li}"
    nodes += [helper.make_node("Reshape", [cur, "shape2"], ["aq"]),
              helper.make_node("DequantizeLinear", ["aq", cur_s_name(len(params) // 2 - 1), cur_zp], ["action"])]
    g = helper.make_graph(nodes, "policy_q", [helper.make_tensor_value_info("observation", TensorProto.FLOAT, ["batch", obs])],
                          [helper.make_tensor_value_info("action", TensorProto.FLOAT, ["batch", act])], inits)
    model = helper.make_model(g, opset_imports=[helper.make_opsetid("", 17)], producer_name="aiverse-train-policy")
    model.ir_version = 8
    onnx.checker.check_model(model)
    onnx.save(model, path)


def cur_s_name(li):
    return f"ys{li}"


def check_ort(path, x, ref, label):
    try:
        import onnxruntime as ort
    except ImportError:
        print(f"{label}: onnxruntime not installed, not checked")
        return
    s = ort.InferenceSession(path, providers=["CPUExecutionProvider"])
    y = s.run(None, {"observation": x.astype(np.float32)})[0]
    print(f"{label}: onnxruntime max |model - mlp| = {np.abs(y - ref).max():.4f}, mean = {np.abs(y - ref).mean():.4f}")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("dataset")
    ap.add_argument("--out", required=True)
    ap.add_argument("--quantize")
    ap.add_argument("--hidden", default="32,32")
    ap.add_argument("--epochs", type=int, default=60)
    ap.add_argument("--lr", type=float, default=3e-3)
    ap.add_argument("--seed", type=int, default=1)
    ap.add_argument("--discrete", action="store_true")
    args = ap.parse_args()
    x, y = load_synds(args.dataset)
    print(f"dataset: {len(x)} rows, observation {x.shape[1]}, action {y.shape[1]}")
    params = train(x, y, [int(h) for h in args.hidden.split(",") if h], args.epochs, args.lr, args.seed, args.discrete)
    ref = forward(params, x)
    print(f"fit: mean |mlp - recorded| = {np.abs(ref - y).mean():.4f}")
    export_float(params, x.shape[1], args.out)
    check_ort(args.out, x, ref, args.out.rsplit("/", 1)[-1])
    if args.quantize:
        export_quantized(params, x, args.quantize)
        check_ort(args.quantize, x, ref, args.quantize.rsplit("/", 1)[-1])


if __name__ == "__main__":
    main()
