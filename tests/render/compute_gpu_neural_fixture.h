#pragma once
#include "compute_gpu_common.h"
#include "engine/neural/GpuNeural.h"
#include "engine/neural/NeuralSession.h"
#include "engine/compute/ComputeProfile.h"
#include <cstring>
#include <map>

// SYNAPSE neural GPU twins (engine/neural/GpuNeural.h) against the CPU reference (engine/neural/NeuralOps.h).
// Models are built in code with seeded random weights so that every kernel kind and its modes run: MatMul (Gemm,
// batched broadcast, fused activations), Conv (groups, dilation, stride, 1-D), ConvTranspose, Pool (max, average
// with / without pads, ceil mode, Lp, global), RowStats / RowApply (softmax, log softmax, layer norm, instance norm),
// Reduce (all modes, argmax / argmin), Copy (transpose, negative-step slice, concat, split, expand, tile, depth to
// space), Gather (run-time indices), Pad (all modes), Resize (linear, nearest, coordinate modes), every pointwise op,
// LSTM (bidirectional) and GRU (both reset modes). One model also runs with a tiny dispatch split to cover kernels
// that need several dispatches.
// Check (Tolerance, float32): |gpu - cpu| <= 1e-4 + 1e-3 |cpu| per output element. The quantized model (deterministic
// mode: QuantizeLinear, QLinearConv, QLinearMatMul, DequantizeLinear, MaxPool, ArgMax) must match bit for bit.
namespace aiverse::computegpu::test {
namespace neural_twin {
using namespace aiverse::neural;

struct ModelBuilder {
    NeuralModel m;
    Rng rng{77};
    int counter = 0;
    std::map<std::string, Shape> feeds;
    ModelBuilder() { m.opset = 20; }
    std::string input(const std::string& name, const Shape& s) {
        m.inputs.push_back({name, DType::Float, s, {}});
        feeds[name] = s;
        return name;
    }
    std::string weights(const Shape& s, float lo = -1.f, float hi = 1.f) {
        TensorData t;
        t.name = "w" + std::to_string(counter++);
        t.shape = s;
        t.floats.resize(size_t(elementCount(s)));
        for (float& f : t.floats) f = lo + (hi - lo) * float(rng.next() % 100000) / 100000.f;
        m.initializers.push_back(t);
        return t.name;
    }
    // Integer tensor of type `type` with values in [lo, hi].
    std::string qtensor(const Shape& s, DType type, int64_t lo, int64_t hi) {
        TensorData t;
        t.name = "q" + std::to_string(counter++);
        t.type = type;
        t.shape = s;
        t.ints.resize(size_t(elementCount(s)));
        for (int64_t& v : t.ints) v = rng.range(lo, hi);
        m.initializers.push_back(t);
        return t.name;
    }
    std::string scalarF(float v) {
        TensorData t;
        t.name = "f" + std::to_string(counter++);
        t.floats = {v};
        m.initializers.push_back(t);
        return t.name;
    }
    std::string floats(const Shape& s, std::vector<float> v) {
        TensorData t;
        t.name = "f" + std::to_string(counter++);
        t.shape = s;
        t.floats = std::move(v);
        m.initializers.push_back(t);
        return t.name;
    }
    std::string ints(const std::vector<int64_t>& v) {
        TensorData t;
        t.name = "i" + std::to_string(counter++);
        t.type = DType::Int64;
        t.shape = {int64_t(v.size())};
        t.ints = v;
        m.initializers.push_back(t);
        return t.name;
    }
    static Attribute ai(const char* n, int64_t v) { Attribute a; a.name = n; a.kind = Attribute::Kind::Int; a.i = v; return a; }
    static Attribute af(const char* n, float v) { Attribute a; a.name = n; a.kind = Attribute::Kind::Float; a.f = v; return a; }
    static Attribute ais(const char* n, std::vector<int64_t> v) { Attribute a; a.name = n; a.kind = Attribute::Kind::Ints; a.ints = std::move(v); return a; }
    static Attribute as(const char* n, const char* v) { Attribute a; a.name = n; a.kind = Attribute::Kind::String; a.s = v; return a; }
    std::vector<std::string> node(const char* op, std::vector<std::string> ins, std::vector<Attribute> attrs = {}, int outs = 1) {
        Node n;
        n.opType = op;
        n.inputs = std::move(ins);
        n.attributes = std::move(attrs);
        for (int k = 0; k < outs; ++k) n.outputs.push_back("v" + std::to_string(counter++));
        m.nodes.push_back(n);
        return n.outputs;
    }
    std::string op(const char* o, std::vector<std::string> ins, std::vector<Attribute> attrs = {}) { return node(o, std::move(ins), std::move(attrs))[0]; }
    void output(const std::string& name) { m.outputs.push_back({name, DType::Float, {}, {}}); }
};

inline ModelBuilder dense() {
    ModelBuilder b;
    const auto x = b.input("x", {3, 24});
    auto h = b.op("Gemm", {x, b.weights({40, 24}), b.weights({40})}, {ModelBuilder::ai("transB", 1)});
    h = b.op("Relu", {h});
    auto y = b.op("Gemm", {h, b.weights({40, 7}), b.weights({1, 7})}, {ModelBuilder::af("alpha", 0.7f), ModelBuilder::af("beta", 1.3f)});
    b.output(y);
    const auto q = b.input("q", {2, 3, 5, 8});
    auto mm = b.op("MatMul", {q, b.weights({3, 8, 6})});            // batch broadcast
    mm = b.op("Gelu", {mm});
    b.output(mm);
    auto v = b.op("MatMul", {b.op("Tanh", {q}), b.weights({8})});    // 1-D B
    b.output(v);
    return b;
}

inline ModelBuilder conv() {
    ModelBuilder b;
    using M = ModelBuilder;
    const auto x = b.input("x", {2, 6, 13, 11});
    auto c = b.op("Conv", {x, b.weights({12, 3, 3, 3}), b.weights({12})},
                  {M::ais("pads", {1, 2, 1, 0}), M::ais("strides", {2, 1}), M::ais("dilations", {1, 2}), M::ai("group", 2)});
    c = b.op("HardSwish", {c});
    b.output(c);
    auto t = b.op("ConvTranspose", {x, b.weights({6, 2, 3, 4}), b.weights({4})},
                  {M::ais("strides", {2, 3}), M::ais("pads", {1, 0, 0, 1}), M::ais("output_padding", {1, 0}), M::ai("group", 2)});
    b.output(t);
    const auto s = b.input("s", {1, 5, 37});
    auto c1 = b.op("Conv", {s, b.weights({4, 5, 5})}, {M::ais("pads", {2, 2}), M::ais("dilations", {3})});
    c1 = b.op("LeakyRelu", {c1}, {M::af("alpha", 0.1f)});
    b.output(c1);
    auto mp = b.op("MaxPool", {x}, {M::ais("kernel_shape", {3, 2}), M::ais("strides", {2, 2}), M::ais("pads", {1, 0, 1, 1})});
    b.output(mp);
    b.output(b.op("AveragePool", {x}, {M::ais("kernel_shape", {3, 3}), M::ais("strides", {2, 2}), M::ais("pads", {1, 1, 1, 1})}));
    b.output(b.op("AveragePool", {x}, {M::ais("kernel_shape", {3, 3}), M::ais("strides", {2, 2}), M::ais("pads", {1, 1, 1, 1}),
                                       M::ai("count_include_pad", 1), M::ai("ceil_mode", 1)}));
    b.output(b.op("LpPool", {x}, {M::ais("kernel_shape", {2, 2}), M::ais("strides", {2, 2}), M::ai("p", 3)}));
    b.output(b.op("GlobalAveragePool", {x}));
    return b;
}

inline ModelBuilder norms() {
    ModelBuilder b;
    using M = ModelBuilder;
    const auto x = b.input("x", {3, 4, 9});
    b.output(b.op("Softmax", {x}, {M::ai("axis", 1)}));
    b.output(b.op("LogSoftmax", {x}, {M::ai("axis", -1)}));
    b.output(b.op("LayerNormalization", {x, b.weights({9}, 0.5f, 1.5f), b.weights({9})}, {M::ai("axis", -1)}));
    b.output(b.op("InstanceNormalization", {x, b.weights({4}, 0.5f, 1.5f), b.weights({4})}));
    for (const char* r : {"ReduceSum", "ReduceMean", "ReduceMax", "ReduceMin", "ReduceProd", "ReduceSumSquare", "ReduceL1", "ReduceL2", "ReduceLogSumExp"})
        b.output(b.op(r, {x, b.ints({0, 2})}, {M::ai("keepdims", 0)}));
    b.output(b.op("ArgMax", {x}, {M::ai("axis", 2)}));
    b.output(b.op("ArgMin", {x}, {M::ai("axis", 1), M::ai("keepdims", 0), M::ai("select_last_index", 1)}));
    return b;
}

inline ModelBuilder layout() {
    ModelBuilder b;
    using M = ModelBuilder;
    const auto x = b.input("x", {2, 8, 5, 6});
    b.output(b.op("Transpose", {x}, {M::ais("perm", {0, 2, 3, 1})}));
    b.output(b.op("Slice", {x, b.ints({4, -1}), b.ints({0, 0}), b.ints({2, 3}), b.ints({-1, -2})}));
    b.output(b.op("Concat", {x, b.op("Neg", {x})}, {M::ai("axis", 1)}));
    for (const auto& o : b.node("Split", {x, b.ints({3, 5})}, {M::ai("axis", 1)}, 2)) b.output(o);
    const auto idx = b.input("idx", {4});
    b.output(b.op("Gather", {x, idx}, {M::ai("axis", 1)}));
    for (const char* mode : {"constant", "reflect", "edge", "wrap"})
        b.output(b.op("Pad", {x, b.ints({0, 0, 2, 1, 0, 0, 1, 3})}, {M::as("mode", mode)}));
    b.output(b.op("Resize", {x, "", b.weights({4}, 1.f, 1.f)}, {M::as("mode", "linear")}));   // scales replaced below
    b.output(b.op("DepthToSpace", {x}, {M::ai("blocksize", 2), M::as("mode", "CRD")}));
    b.output(b.op("Expand", {b.op("Sigmoid", {b.input("e", {1, 6})}), b.ints({3, 1, 6})}));
    b.output(b.op("Tile", {b.op("Abs", {b.input("t", {2, 3})}), b.ints({2, 2})}));
    // fix the resize scales to [1, 1, 1.6, 2.5]
    for (TensorData& t : b.m.initializers)
        if (t.shape == Shape{4} && t.floats.size() == 4 && t.floats[0] == 1.f && t.floats[1] == 1.f) t.floats = {1, 1, 1.6f, 2.5f};
    b.output(b.op("Resize", {x, "", "", b.ints({2, 8, 3, 13})},
                  {M::as("mode", "nearest"), M::as("coordinate_transformation_mode", "align_corners"), M::as("nearest_mode", "round_prefer_ceil")}));
    return b;
}

// Index / scan kernels of speech models (stage N8): GatherElements, GatherND (batch dims), ScatterND (none, add with
// duplicate rows), CumSum (all modes), RandomNormalLike / RandomUniformLike (counter-based, same hash on both sides).
inline ModelBuilder scatter() {
    ModelBuilder b;
    using M = ModelBuilder;
    const auto x = b.input("x", {3, 4, 5});
    b.output(b.op("GatherElements", {x, b.qtensor({3, 2, 5}, DType::Int64, -4, 3)}, {M::ai("axis", 1)}));
    b.output(b.op("GatherND", {x, b.qtensor({2, 2}, DType::Int64, 0, 2)}));
    b.output(b.op("GatherND", {x, b.qtensor({3, 2, 1}, DType::Int64, 0, 3)}, {M::ai("batch_dims", 1)}));
    b.output(b.op("ScatterND", {x, b.qtensor({2, 2}, DType::Int64, 0, 2), b.weights({2, 5})}));
    b.output(b.op("ScatterND", {x, b.qtensor({3, 1}, DType::Int64, 0, 2), b.weights({3, 4, 5})}, {M::as("reduction", "add")}));
    b.output(b.op("CumSum", {x, b.ints({1})}));
    b.output(b.op("CumSum", {x, b.ints({-1})}, {M::ai("exclusive", 1), M::ai("reverse", 1)}));
    b.output(b.op("RandomNormalLike", {x}, {M::af("scale", 0.5f)}));
    b.output(b.op("RandomUniformLike", {x}, {M::af("low", -1.f)}));
    return b;
}

// Data-dependent shapes (stage N8b): NonZero of a run-time mask into GatherND, Range up to a run-time count. Both
// sessions plan at their first run; the GPU one checks its guards between frames.
inline ModelBuilder dynamicShapes() {
    ModelBuilder b;
    using M = ModelBuilder;
    const auto x = b.input("x", {3, 4});
    const auto pos = b.op("Greater", {x, b.scalarF(0.f)});
    b.output(b.op("GatherND", {x, b.op("Transpose", {b.op("NonZero", {pos})}, {M::ais("perm", {1, 0})})}));
    const auto count = b.op("Cast", {b.op("ReduceSum", {b.op("Cast", {pos}, {M::ai("to", 1)})}, {M::ai("keepdims", 0)})}, {M::ai("to", 7)});
    const auto r = b.op("Range", {b.qtensor({}, DType::Int64, 0, 0), count, b.qtensor({}, DType::Int64, 1, 1)});
    b.output(b.op("Mul", {b.op("Cast", {r}, {M::ai("to", 1)}), b.scalarF(0.5f)}));
    return b;
}

inline ModelBuilder pointwise() {
    ModelBuilder b;
    using M = ModelBuilder;
    const auto x = b.input("x", {4, 3, 7});
    const auto y = b.input("y", {3, 1});
    for (const char* u : {"Relu", "Sigmoid", "Tanh", "HardSwish", "Exp", "Neg", "Abs", "Erf", "Softplus", "Floor", "Ceil", "Round",
                          "Sin", "Cos", "Atan", "Sign", "Mish", "Softsign", "Not"})
        b.output(b.op(u, {x}));
    const auto pos = b.op("Add", {b.op("Abs", {x}), b.weights({1}, 0.1f, 0.1f)});
    b.output(b.op("Sqrt", {pos}));
    b.output(b.op("Log", {pos}));
    b.output(b.op("Reciprocal", {pos}));
    b.output(b.op("Gelu", {x}, {M::as("approximate", "tanh")}));
    b.output(b.op("Elu", {x}, {M::af("alpha", 0.7f)}));
    b.output(b.op("Selu", {x}));
    b.output(b.op("HardSigmoid", {x}, {M::af("alpha", 0.3f), M::af("beta", 0.4f)}));
    b.output(b.op("LeakyRelu", {x}, {M::af("alpha", 0.05f)}));
    b.output(b.op("Clip", {x, b.weights({1}, -0.4f, -0.4f), b.weights({1}, 0.3f, 0.3f)}));
    for (const char* bo : {"Add", "Sub", "Mul", "Div", "Max", "Min", "PRelu", "Equal", "Less", "Greater", "LessOrEqual", "GreaterOrEqual", "And", "Or"})
        b.output(b.op(bo, {x, y}));
    b.output(b.op("Pow", {x, b.weights({1}, 3.f, 3.f)}));
    b.output(b.op("Pow", {pos, y}));
    b.output(b.op("Mod", {x, y}, {M::ai("fmod", 1)}));
    b.output(b.op("Mod", {b.op("Mul", {x, b.weights({1}, 5.f, 5.f)}), b.weights({1}, 0.7f, 0.7f)}));
    b.output(b.op("Where", {b.op("Greater", {x, y}), x, y}));
    b.output(b.op("Sum", {x, y, x}));
    b.output(b.op("Mean", {x, y}));
    return b;
}

// STFT (onesided, window, hop) as Kokoro's iSTFTNet uses it: planned as a strided frame copy and a DFT matrix product.
inline ModelBuilder spectral() {
    ModelBuilder b;
    using M = ModelBuilder;
    const auto sig = b.input("sig", {2, 125});
    b.output(b.op("STFT", {sig, b.qtensor({}, DType::Int64, 5, 5), b.weights({20}, 0.f, 1.f), b.qtensor({}, DType::Int64, 20, 20)},
                  {M::ai("onesided", 1)}));
    return b;
}

inline ModelBuilder recurrent() {
    ModelBuilder b;
    using M = ModelBuilder;
    const int64_t H = 6;
    const auto x = b.input("x", {7, 3, 5});
    for (const auto& o : b.node("LSTM", {x, b.weights({2, 4 * H, 5}), b.weights({2, 4 * H, H}), b.weights({2, 8 * H})},
                                {M::ai("hidden_size", H), M::as("direction", "bidirectional")}, 3))
        b.output(o);
    for (int lbr = 0; lbr < 2; ++lbr)
        for (const auto& o : b.node("GRU", {x, b.weights({1, 3 * H, 5}), b.weights({1, 3 * H, H}), b.weights({1, 6 * H})},
                                    {M::ai("hidden_size", H), M::ai("linear_before_reset", lbr), M::as("direction", lbr ? "forward" : "reverse")}, 2))
            b.output(o);
    return b;
}

// Quantized model for the deterministic mode: per-tensor / per-channel / per-column scales, uint8 and int8 outputs,
// multipliers above and below 2^-32 (both requantization branches of the GLSL 64-bit emulation), clamping.
inline ModelBuilder quantized() {
    ModelBuilder b;
    using M = ModelBuilder;
    const auto x = b.input("x", {2, 4, 10, 9});
    const auto xs = b.scalarF(1.f / 100.f), xz = b.qtensor({}, DType::UInt8, 120, 130);
    const auto xq = b.op("QuantizeLinear", {x, xs, xz});
    // conv 1: per-channel int8 weights, int32 bias, uint8 output
    const auto c1s = b.scalarF(0.02f), c1z = b.qtensor({}, DType::UInt8, 90, 110);
    std::vector<float> w1s(8);
    for (size_t i = 0; i < w1s.size(); ++i) w1s[i] = 0.001f * float(1 + i);
    const auto c1 = b.op("QLinearConv", {xq, xs, xz, b.qtensor({8, 4, 3, 3}, DType::Int8, -127, 127), b.floats({8}, w1s),
                                         b.qtensor({8}, DType::Int8, 0, 0), c1s, c1z, b.qtensor({8}, DType::Int32, -3000, 3000)},
                         {M::ais("kernel_shape", {3, 3}), M::ais("pads", {1, 1, 1, 1}), M::ais("strides", {2, 1})});
    b.output(c1);
    const auto mp = b.op("MaxPool", {c1}, {M::ais("kernel_shape", {2, 2}), M::ais("strides", {1, 2})});
    // conv 2: grouped, per-tensor uint8 weights with zero point, int8 output, large multiplier (n < 32)
    const auto c2s = b.scalarF(0.0004f), c2z = b.qtensor({}, DType::Int8, -5, 5);
    const auto c2 = b.op("QLinearConv", {mp, c1s, c1z, b.qtensor({6, 4, 2, 2}, DType::UInt8, 0, 255), b.scalarF(0.01f),
                                         b.qtensor({}, DType::UInt8, 125, 131), c2s, c2z},
                         {M::ais("kernel_shape", {2, 2}), M::ai("group", 2)});
    b.output(c2);
    const auto fl = b.op("Flatten", {c2});
    // matmul: per-column int8 weights, uint8 output
    const int64_t K = 6 * 3 * 3;   // c1 [2,8,5,9] -> pool [2,8,4,4] -> c2 [2,6,3,3]
    std::vector<float> ms(7);
    for (size_t i = 0; i < ms.size(); ++i) ms[i] = 0.003f * float(1 + i);
    const auto ys = b.scalarF(0.05f), yz = b.qtensor({}, DType::UInt8, 128, 128);
    const auto yq = b.op("QLinearMatMul", {fl, c2s, c2z, b.qtensor({K, 7}, DType::Int8, -127, 127), b.floats({7}, ms),
                                           b.qtensor({7}, DType::Int8, -3, 3), ys, yz});
    b.output(yq);
    b.output(b.op("DequantizeLinear", {yq, ys, yz}));
    b.output(b.op("ArgMax", {yq}, {M::ai("axis", 1)}));
    // per-axis quantize to int8 and back
    std::vector<float> ax(4);
    for (size_t i = 0; i < ax.size(); ++i) ax[i] = 0.004f * float(1 + i);
    const auto axs = b.floats({4}, ax), axz = b.qtensor({4}, DType::Int8, -10, 10);
    const auto q8 = b.op("QuantizeLinear", {x, axs, axz}, {M::ai("axis", 1)});
    b.output(q8);
    b.output(b.op("DequantizeLinear", {q8, axs, axz}, {M::ai("axis", 1)}));
    return b;
}

inline void compareModel(gfx::Device& d, const char* name, ModelBuilder b, uint32_t split = 0, bool exact = false) {
    SessionOptions cpuOpt;
    cpuOpt.deterministic = exact;
    for (const auto& [n, s] : b.feeds) cpuOpt.inputShapes.push_back({n, s});
    SessionOptions gpuOpt = cpuOpt;
    gpuOpt.backend = Backend::Gpu;
    gpuOpt.device = &d;
    NeuralSession cpu, gpu;
    std::string error;
    const bool cpuOk = cpu.create(b.m, cpuOpt, error);
    require(cpuOk, std::string("neural ") + name + " CPU plan: " + error, d);
    const bool gpuOk = gpu.create(b.m, gpuOpt, error);
    require(gpuOk, std::string("neural ") + name + " GPU plan: " + error, d);
    require(gpu.onGpu(), std::string("neural ") + name + " not on the GPU", d);
    Rng r(1000 + uint64_t(name[0]));
    for (const auto& [n, s] : b.feeds) {
        auto a = cpu.input(n), g = gpu.input(n);
        for (size_t i = 0; i < a.size(); ++i) {
            a[i] = n == "idx" ? float(int64_t(r.next() % 16) - 8) : float(int64_t(r.next() % 20001) - 10000) / 10000.f;
            g[i] = a[i];
        }
    }
    cpu.run();
    // split > 0: run through the kernels directly with a small dispatch size
    if (split) {
        GpuNeuralRunner runner;
        require(runner.initialize(d, gpu.plan()), std::string("neural ") + name + " runner", d);
        runner.kernels().splitThreads = split;
        submit(d, [&] {
            for (const PlanIo& io : gpu.plan().inputs) runner.writeInput(d, io.slot, gpu.input(io.name).data(), io.count());
            return runner.encode(d, gpu.plan());
        });
        std::vector<float> back;
        require(runner.readOutputs(d, back), "neural split read", d);
        for (const PlanIo& io : gpu.plan().outputs)
            if (!(io.slot & kSlotConst)) std::copy_n(back.data() + io.slot, io.count(), gpu.arena().data() + io.slot);
        runner.shutdown(d);
    } else {
        require(gpu.run(), std::string("neural ") + name + " GPU run: " + gpu.lastError(), d);
    }
    double worst = 0;
    size_t checked = 0;
    for (const PlanIo& io : cpu.plan().outputs) {
        const auto a = cpu.output(io.name), g = gpu.output(io.name);
        require(a.size() == g.size(), std::string("neural ") + name + " output size " + io.name, d);
        for (size_t i = 0; i < a.size(); ++i) {
            const double err = std::fabs(double(a[i]) - double(g[i]));
            const bool bothNan = std::isnan(a[i]) && std::isnan(g[i]);
            const bool sameBits = std::memcmp(&a[i], &g[i], 4) == 0;
            if (exact ? !sameBits : (!bothNan && !(err <= 1e-4 + 1e-3 * std::fabs(double(a[i])))))
                throw std::runtime_error(std::string("neural ") + name + " output " + io.name + "[" + std::to_string(i) + "] gpu " +
                                         std::to_string(g[i]) + " cpu " + std::to_string(a[i]));
            if (!bothNan) worst = std::max(worst, err);
            ++checked;
        }
    }
 std::cout << "COMPUTE GPU neural " << name << (split ? " (split dispatch)" : "") << (exact ? " (deterministic, bit-exact)" : "") << " PASS: " << cpu.plan().steps.size() << " steps, "
              << checked << " outputs, max err " << worst << '\n';
}
// Compute Profiler rows: a profiled GPU run counts its kernel families on the GPU path, with upload / read-back bytes,
// and returns the same bits as an unprofiled run.
inline void profiledRun(gfx::Device& d) {
    ModelBuilder b = dense();
    SessionOptions o;
    for (const auto& [n, s] : b.feeds) o.inputShapes.push_back({n, s});
    o.backend = Backend::Gpu;
    o.device = &d;
    aiverse::compute::ComputeProfiler profiler;
    NeuralSession plain, profiled;
    std::string error;
    require(plain.create(b.m, o, error), "neural profiled plan: " + error, d);
    o.profiler = &profiler;
    require(profiled.create(b.m, o, error), "neural profiled plan: " + error, d);
    for (const auto& [n, s] : b.feeds) {
        auto a = plain.input(n), g = profiled.input(n);
        for (size_t i = 0; i < a.size(); ++i) a[i] = g[i] = float(int(i % 17) - 8) / 8.f;
    }
    require(profiler.start(4), "profiler start", d);
    require(plain.run() && profiled.run(), "neural profiled GPU run: " + profiled.lastError(), d);
    for (uint64_t f = 1; f <= 4; ++f) {
        if (f > 1) require(profiled.run(), "neural profiled GPU run", d);
        profiler.endFrame(d, f);
    }
    for (const PlanIo& io : plain.plan().outputs) {
        const auto a = plain.output(io.name), g = profiled.output(io.name);
        require(a.size() == g.size() && std::memcmp(a.data(), g.data(), a.size() * 4) == 0, "neural profiled run changed the result", d);
    }
    const int gemm = aiverse::compute::computeTwinIndex("neural.gemm");
    uint32_t calls = 0, timed = 0, untimed = 0;
    uint64_t up = 0, down = 0;
    for (const auto& fr : profiler.frames()) {
        for (const auto& t : fr.twins) { up += t.uploadBytes; down += t.readbackBytes; }
        calls += fr.twins[size_t(gemm)].gpuCalls;
        timed += fr.twins[size_t(gemm)].gpuTimed;
        untimed += fr.twins[size_t(gemm)].gpuUntimed;
        require(fr.twins[size_t(gemm)].cpuCalls == 0, "neural profiled GPU run counted on the CPU path", d);
    }
    require(profiler.frames().size() == 4 && calls >= 4 && up > 0 && down > 0,
            "neural profiler rows: frames " + std::to_string(profiler.frames().size()) + " gemm GPU calls " + std::to_string(calls), d);
    std::cout << "COMPUTE GPU neural profiler PASS: " << profiled.stepGroups().size() << " kernel family runs per model run, neural.gemm "
              << calls << " GPU calls in 4 frames (" << timed << " timed, " << untimed << " untimed), upload " << up << " B, read-back "
              << down << " B\n";
}
} // namespace neural_twin

inline void runNeural(gfx::Device& d) {
    using namespace neural_twin;
    if (!aiverse::neural::GpuNeuralKernels::supported(d)) {
        std::cout << "COMPUTE GPU neural SKIP\n";
        return;
    }
    compareModel(d, "dense", dense());
    compareModel(d, "conv", conv());
    compareModel(d, "norms", norms());
    compareModel(d, "layout", layout());
    compareModel(d, "pointwise", pointwise());
    compareModel(d, "spectral", spectral());
    compareModel(d, "recurrent", recurrent());
    compareModel(d, "scatter", scatter());
    compareModel(d, "dynamic shapes", dynamicShapes());
    compareModel(d, "conv", conv(), 97);
    compareModel(d, "quantized", quantized(), 0, true);
    compareModel(d, "quantized", quantized(), 53, true);
    profiledRun(d);
}
} // namespace aiverse::computegpu::test
