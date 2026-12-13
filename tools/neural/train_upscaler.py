#!/usr/bin/env python3
"""SYNAPSE: train a small x2 image upscaler and export it to ONNX for engine/neural/NeuralImage.h.

Network (ESPCN-like, residual over bilinear):
    up  = Resize(x, x2, linear, half_pixel)
    y   = up + DepthToSpace(conv3x3(relu(conv3x3(relu(conv3x3(x, 3->F)), F->F)), F->12), 2)
Input [1, 3, H, W] (RGB in [0, 1], dynamic H and W), output [1, 3, 2H, 2W].
Training pairs: random HR patches of the given images, LR = 2x2 box average. numpy + Pillow + onnx; onnxruntime is
optional and only used to check the export.

    python3 tools/neural/train_upscaler.py img1.png img2.png ... --out upscale_x2.onnx [--steps 3000]
"""
import argparse

import numpy as np
from numpy.lib.stride_tricks import sliding_window_view


def load(paths):
    from PIL import Image
    out = []
    for p in paths:
        a = np.asarray(Image.open(p).convert("RGB"), np.float32) / 255.0
        out.append(a.transpose(2, 0, 1))
    return out


def box_down(hr):   # [N, C, 2h, 2w] -> [N, C, h, w]
    n, c, h, w = hr.shape
    return hr.reshape(n, c, h // 2, 2, w // 2, 2).mean(axis=(3, 5))


def bilinear_up(x):  # ONNX Resize linear, half_pixel, x2, clamped edges
    n, c, h, w = x.shape

    def axis_weights(size):
        o = (np.arange(2 * size) + 0.5) / 2 - 0.5
        o = np.clip(o, 0, size - 1)
        i0 = np.floor(o).astype(int)
        i1 = np.minimum(i0 + 1, size - 1)
        return i0, i1, (o - i0).astype(np.float32)

    y0, y1, fy = axis_weights(h)
    x0, x1, fx = axis_weights(w)
    rows = x[:, :, y0, :] * (1 - fy)[None, None, :, None] + x[:, :, y1, :] * fy[None, None, :, None]
    return rows[:, :, :, x0] * (1 - fx) + rows[:, :, :, x1] * fx


def im2col(x):       # [N, C, H, W] -> [N*H*W, C*9], zero padding 1
    n, c, h, w = x.shape
    p = np.pad(x, ((0, 0), (0, 0), (1, 1), (1, 1)))
    v = sliding_window_view(p, (3, 3), axis=(2, 3))          # N, C, H, W, 3, 3
    return v.transpose(0, 2, 3, 1, 4, 5).reshape(n * h * w, c * 9)


def col2im(cols, shape):  # adjoint of im2col
    n, c, h, w = shape
    g = cols.reshape(n, h, w, c, 3, 3)
    out = np.zeros((n, c, h + 2, w + 2), np.float32)
    for dy in range(3):
        for dx in range(3):
            out[:, :, dy:dy + h, dx:dx + w] += g[:, :, :, :, dy, dx].transpose(0, 3, 1, 2)
    return out[:, :, 1:-1, 1:-1]


def conv(x, w, b):   # w [O, C, 3, 3]
    n, c, h, wd = x.shape
    cols = im2col(x)
    y = cols @ w.reshape(w.shape[0], -1).T + b
    return y.reshape(n, h, wd, -1).transpose(0, 3, 1, 2), cols


def d2s(x, r=2):     # DepthToSpace DCR
    n, c, h, w = x.shape
    return x.reshape(n, r, r, c // (r * r), h, w).transpose(0, 3, 4, 1, 5, 2).reshape(n, c // (r * r), h * r, w * r)


def s2d(y, r=2):     # adjoint of d2s
    n, c, h, w = y.shape
    return y.reshape(n, c, h // r, r, w // r, r).transpose(0, 3, 5, 1, 2, 4).reshape(n, c * r * r, h // r, w // r)


def forward(params, x, keep=False):
    w1, b1, w2, b2, w3, b3 = params
    z1, c1 = conv(x, w1, b1); a1 = np.maximum(z1, 0)
    z2, c2 = conv(a1, w2, b2); a2 = np.maximum(z2, 0)
    z3, c3 = conv(a2, w3, b3)
    y = bilinear_up(x) + d2s(z3)
    return (y, (x, c1, z1, a1, c2, z2, a2, c3)) if keep else y


def train(images, feat, steps, lr, seed, patch=64, batch=16):
    rng = np.random.default_rng(seed)
    def init(o, c):
        return rng.normal(0, np.sqrt(2.0 / (c * 9)), (o, c, 3, 3)).astype(np.float32), np.zeros(o, np.float32)
    w1, b1 = init(feat, 3); w2, b2 = init(feat, feat); w3, b3 = init(12, feat)
    w3 *= 0.1
    params = [w1, b1, w2, b2, w3, b3]
    m = [np.zeros_like(p) for p in params]; v = [np.zeros_like(p) for p in params]
    for step in range(1, steps + 1):
        hr = []
        for _ in range(batch):
            img = images[rng.integers(len(images))]
            y0 = rng.integers(0, img.shape[1] - patch + 1) & ~1
            x0 = rng.integers(0, img.shape[2] - patch + 1) & ~1
            p = img[:, y0:y0 + patch, x0:x0 + patch]
            if rng.random() < 0.5: p = p[:, :, ::-1]
            hr.append(p)
        hr = np.stack(hr).astype(np.float32)
        lr_ = box_down(hr)
        y, (x, c1, z1, a1, c2, z2, a2, c3) = forward(params, lr_, keep=True)
        g = 2 * (y - hr) / y.size
        g3 = s2d(g)                                            # dL/dz3
        n, _, h, wd = g3.shape
        g3f = g3.transpose(0, 2, 3, 1).reshape(-1, 12)
        gw3 = (g3f.T @ c3).reshape(params[4].shape); gb3 = g3f.sum(0)
        ga2 = col2im(g3f @ params[4].reshape(12, -1), a2.shape) * (z2 > 0)
        g2f = ga2.transpose(0, 2, 3, 1).reshape(-1, feat)
        gw2 = (g2f.T @ c2).reshape(params[2].shape); gb2 = g2f.sum(0)
        ga1 = col2im(g2f @ params[2].reshape(feat, -1), a1.shape) * (z1 > 0)
        g1f = ga1.transpose(0, 2, 3, 1).reshape(-1, feat)
        gw1 = (g1f.T @ c1).reshape(params[0].shape); gb1 = g1f.sum(0)
        grads = [gw1, gb1, gw2, gb2, gw3, gb3]
        for k in range(6):
            m[k] = 0.9 * m[k] + 0.1 * grads[k]
            v[k] = 0.999 * v[k] + 0.001 * grads[k] ** 2
            params[k] -= (lr * (m[k] / (1 - 0.9 ** step)) / (np.sqrt(v[k] / (1 - 0.999 ** step)) + 1e-8)).astype(np.float32)
        if step % 500 == 0 or step == steps:
            mse = float(np.mean((y - hr) ** 2)); base = float(np.mean((bilinear_up(lr_) - hr) ** 2))
            print(f"step {step}: PSNR {10 * np.log10(1 / mse):.2f} dB (bilinear {10 * np.log10(1 / base):.2f} dB)")
    return params


def export(params, path):
    import onnx
    from onnx import TensorProto, helper, numpy_helper
    names = ["W1", "B1", "W2", "B2", "W3", "B3"]
    inits = [numpy_helper.from_array(p.astype(np.float32), n) for p, n in zip(params, names)]
    inits.append(numpy_helper.from_array(np.array([1, 1, 2, 2], np.float32), "scales"))
    nodes = [
        helper.make_node("Conv", ["image", "W1", "B1"], ["z1"], pads=[1, 1, 1, 1]),
        helper.make_node("Relu", ["z1"], ["a1"]),
        helper.make_node("Conv", ["a1", "W2", "B2"], ["z2"], pads=[1, 1, 1, 1]),
        helper.make_node("Relu", ["z2"], ["a2"]),
        helper.make_node("Conv", ["a2", "W3", "B3"], ["z3"], pads=[1, 1, 1, 1]),
        helper.make_node("DepthToSpace", ["z3"], ["res"], blocksize=2, mode="DCR"),
        helper.make_node("Resize", ["image", "", "scales"], ["up"], mode="linear", coordinate_transformation_mode="half_pixel"),
        helper.make_node("Add", ["up", "res"], ["upscaled"]),
    ]
    g = helper.make_graph(nodes, "upscale_x2", [helper.make_tensor_value_info("image", TensorProto.FLOAT, [1, 3, "h", "w"])],
                          [helper.make_tensor_value_info("upscaled", TensorProto.FLOAT, [1, 3, "h2", "w2"])], inits)
    model = helper.make_model(g, opset_imports=[helper.make_opsetid("", 17)], producer_name="aiverse-train-upscaler")
    model.ir_version = 8
    onnx.checker.check_model(model)
    onnx.save(model, path)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("images", nargs="+")
    ap.add_argument("--out", required=True)
    ap.add_argument("--features", type=int, default=16)
    ap.add_argument("--steps", type=int, default=3000)
    ap.add_argument("--lr", type=float, default=2e-3)
    ap.add_argument("--seed", type=int, default=1)
    args = ap.parse_args()
    images = load(args.images)
    params = train(images, args.features, args.steps, args.lr, args.seed)
    export(params, args.out)
    try:
        import onnxruntime as ort
        x = box_down(images[0][None, :, :128, :128])
        y = ort.InferenceSession(args.out, providers=["CPUExecutionProvider"]).run(None, {"image": x.astype(np.float32)})[0]
        print(f"onnxruntime max |onnx - numpy| = {np.abs(y - forward(params, x)).max():.2e}")
    except ImportError:
        print("onnxruntime not installed, export not checked")


if __name__ == "__main__":
    main()
